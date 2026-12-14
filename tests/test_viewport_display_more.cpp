// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// docs/commands/display_modes_more.md, section 5: pictures of Technical, Artistic, Rendered, an object's own display
// mode, Shade, ShadeSelected and FlatShade, drawn the way ViewCaptureToFile draws them (run in the capture child process
// of dnurbs_viewport_tests, which has OpenGL).
#include <QImage>
#include <QLineF>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>

#include "ViewportWidget.h"
#include "core/Document.h"
#include "core/Sdf.h"
#include "core/SdfGlsl.h"
#include "core/Shadows.h"

namespace {
ON_Brep boxOf(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                       ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    return *b;
}
ON_Brep ballOf(const ON_3dPoint& c, double r)
{
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(c, r)));
    return *b;
}
int grey(QRgb c) { return (qRed(c) + qGreen(c) + qBlue(c)) / 3; }
// DN_MODES_DUMP=<folder>: every picture saved there too, numbered, to look at.
QImage dumped(QImage pic, ViewportWidget& vp)
{
    static int n = 0;
    if (const char* dir = std::getenv("DN_MODES_DUMP"))
        pic.save(QStringLiteral("%1/%2_%3.png").arg(QString::fromLocal8Bit(dir)).arg(++n, 2, 10, QChar(u'0')).arg(ViewportWidget::displayModeName(vp.displayMode())));
    return pic;
}
QImage picture(ViewportWidget& vp)
{
    ViewportWidget::CaptureOptions o;
    o.width = 640, o.height = 480;
    return dumped(vp.capture(o), vp);
}
QImage picture(ViewportWidget& vp, ViewportWidget::DisplayMode mode)
{
    vp.setDisplayMode(mode);
    return picture(vp);
}
}  // namespace

void sdfRaymarchChecks(const std::function<void(bool, const char*)>& check);

void displayModesMoreChecks(const std::function<void(bool, const char*)>& check)
{
    using M = ViewportWidget::DisplayMode;
    // Rows 1 and 2: a box at the left and a sphere at the right, seen from the Front.
    {
        dn::Document doc;
        doc.add(boxOf(-30, -10, 0, -10, 10, 20));
        doc.add(ballOf(ON_3dPoint(20, 0, 10), 9));
        ViewportWidget vp(ViewportWidget::View::Front, QStringLiteral("Front"));
        vp.resize(640, 480);
        vp.setDocument(&doc);
        ON_BoundingBox all;
        for (const auto& o : doc.objects()) all.Union(o.geometry->BoundingBox());
        vp.zoomTo(all);
        auto at = [&](const QImage& pic, double x, double z) {
            const QPointF s = vp.worldToScreen(ON_3dPoint(x, -10, z));
            return pic.pixel(int(s.x()), int(s.y()));
        };
        // The darkest pixel across a line at (x, z), looking `reach` pixels each way along x.
        auto darkest = [&](const QImage& pic, double x, double z, int reach = 3) {
            int d = 255;
            const QPointF s = vp.worldToScreen(ON_3dPoint(x, -10, z));
            for (int k = -reach; k <= reach; ++k) d = std::min(d, grey(pic.pixel(int(s.x()) + k, int(s.y()))));
            return d;
        };
        const QImage tech = picture(vp, M::Technical);
        std::printf("    Technical: background %d, box face %d, sphere face %d, box outline %d, sphere outline %d\n", grey(tech.pixel(3, 3)),
                    grey(at(tech, -20, 10)), grey(at(tech, 20, 10)), darkest(tech, -30, 10), darkest(tech, 29, 10));
        check(grey(tech.pixel(3, 3)) >= 250, "row 1: Technical draws on white");
        check(grey(at(tech, -20, 10)) >= 250 && grey(at(tech, 20, 10)) >= 250, "row 1: Technical faces white (not shaded)");
        // How much ink across a line, in pixels of full black.
        auto ink = [&](const QImage& pic, double x, double z) {
            double sum = 0;
            const QPointF p = vp.worldToScreen(ON_3dPoint(x, -10, z));
            for (int k = -3; k <= 3; ++k) sum += (255 - grey(pic.pixel(int(p.x()) + k, int(p.y())))) / 235.0;
            return sum;
        };
        {
            const QPointF p = vp.worldToScreen(ON_3dPoint(11, -10, 10)), q = vp.worldToScreen(ON_3dPoint(-30, -10, 10));
            std::printf("    across the sphere's outline:");
            for (int k = -4; k <= 4; ++k) std::printf(" %d", grey(tech.pixel(int(p.x()) + k, int(p.y()))));
            std::printf("; the box's edge:");
            for (int k = -4; k <= 4; ++k) std::printf(" %d", grey(tech.pixel(int(q.x()) + k, int(q.y()))));
            std::printf("\n");
        }
        std::printf("    Technical ink: box edges %.2f %.2f, sphere outline %.2f pixels\n", ink(tech, -30, 10), ink(tech, -10, 10), ink(tech, 29, 10));
        check(darkest(tech, -30, 10) < 100 && darkest(tech, -10, 10) < 100 && ink(tech, -30, 10) > 1.2 && ink(tech, -10, 10) > 1.2,
              "row 1: Technical draws the box's edges black");
        check(darkest(tech, 29, 10) < 60 && darkest(tech, 11, 10) < 60 && ink(tech, 29, 10) > 2, "row 1: Technical draws the sphere's outline thick");

        const QImage art = picture(vp, M::Artistic);
        const QRgb paper = art.pixel(5, 5);
        int lo = 255, hi = 0;
        for (int x = 5; x < 60; ++x) lo = std::min(lo, grey(art.pixel(x, 5))), hi = std::max(hi, grey(art.pixel(x, 5)));
        std::printf("    Artistic: paper %d %d %d (grain %d..%d), box outline %d, sphere outline %d\n", qRed(paper), qGreen(paper), qBlue(paper),
                    lo, hi, darkest(art, -30, 10, 4), darkest(art, 29, 10, 4));
        check(qRed(paper) > qBlue(paper) + 4 && grey(paper) > 200, "row 2: Artistic background is paper (warm)");
        check(hi - lo >= 3, "row 2: Artistic paper has grain");
        check(darkest(art, -30, 10, 4) < 150 && darkest(art, 29, 10, 4) < 150, "row 2: Artistic draws the same lines in pencil");
        check(grey(at(art, -20, 10)) > 200, "row 2: Artistic faces are paper");
    }
    // Hidden lines: Technical leaves out the box's back edges (Perspective, the vertical edge at the far corner).
    {
        dn::Document doc;
        doc.add(boxOf(-10, -10, 0, 10, 10, 20));
        ViewportWidget vp(ViewportWidget::View::Perspective, QStringLiteral("Perspective"));
        vp.resize(640, 480);
        vp.setDocument(&doc);
        vp.zoomTo(doc.objects()[0].geometry->BoundingBox());
        ON_3dPoint eye;
        ON_3dVector fwd, up;
        double focal = 0;
        vp.cameraFrame(eye, fwd, up, focal);
        // The bottom corner farthest from the eye: its upright edge lies behind the box.
        ON_3dPoint far(0, 0, 0);
        double best = -1;
        for (double x : {-10.0, 10.0})
            for (double y : {-10.0, 10.0})
                if (const double d = eye.DistanceTo(ON_3dPoint(x, y, 0)); d > best) best = d, far = ON_3dPoint(x, y, 0);
        const QPointF s = vp.worldToScreen(ON_3dPoint(far.x, far.y, 10));
        auto darkNear = [&](const QImage& pic) {
            int d = 255;
            for (int k = -2; k <= 2; ++k) d = std::min(d, grey(pic.pixel(int(s.x()) + k, int(s.y()))));
            return d;
        };
        const QImage wire = picture(vp, M::Wireframe), tech = picture(vp, M::Technical);
        std::printf("    hidden back edge: Wireframe %d, Technical %d\n", darkNear(wire), darkNear(tech));
        check(darkNear(wire) < 120, "the back edge is there in Wireframe");
        check(darkNear(tech) > 235, "row 1: Technical does not draw hidden lines");
        // Intersections: a second box passing through the first gives lines; apart, none.
        dn::Document two;
        two.add(boxOf(-10, -10, 0, 10, 10, 20));
        two.add(boxOf(0, -5, 5, 20, 5, 15));
        vp.setDocument(&two);
        picture(vp, M::Technical);
        const size_t crossing = vp.intersectionLineCount();
        dn::Document apart;
        apart.add(boxOf(-10, -10, 0, 10, 10, 20));
        apart.add(boxOf(30, -5, 5, 50, 5, 15));
        vp.setDocument(&apart);
        picture(vp, M::Technical);
        std::printf("    Technical intersections: %zu lines crossing, %zu apart\n", crossing, vp.intersectionLineCount());
        check(crossing >= 4 && vp.intersectionLineCount() == 0, "Technical draws where objects pass through each other");
        vp.setDocument(nullptr);
    }
    // Row 3: Rendered, a red box in its colour; with shadows on, its shadow on the ground.
    {
        dn::Document doc;
        const int red = doc.addLayer({"red", ON_Color(210, 40, 30), true, false});
        doc.add(boxOf(-10, -10, 0, 10, 10, 20), red);
        ViewportWidget vp(ViewportWidget::View::Perspective, QStringLiteral("Perspective"));
        vp.resize(640, 480);
        vp.setDocument(&doc);
        ON_BoundingBox wide = doc.objects()[0].geometry->BoundingBox();
        wide.Set(ON_3dPoint(-40, -40, 0), true);
        wide.Set(ON_3dPoint(40, 40, 0), true);
        vp.zoomTo(wide);
        const dn::ShadowSettings keep = dn::shadowSettings();
        dn::ShadowSettings off = keep;
        off.on = false;
        dn::setShadowSettings(off);
        const QImage plain = picture(vp, M::Rendered);
        const QPointF top = vp.worldToScreen(ON_3dPoint(0, 0, 20));
        const QRgb face = plain.pixel(int(top.x()), int(top.y()));
        const QRgb high = plain.pixel(320, 4), low = plain.pixel(320, 475);
        std::printf("    Rendered: box top %d %d %d, sky top %d %d %d, bottom %d %d %d\n", qRed(face), qGreen(face), qBlue(face), qRed(high),
                    qGreen(high), qBlue(high), qRed(low), qGreen(low), qBlue(low));
        check(qRed(face) > qGreen(face) + 60 && qRed(face) > qBlue(face) + 60, "row 3: Rendered shades the object in its colour");
        check(qBlue(high) > qRed(high) + 20 && grey(low) > grey(high), "row 3: Rendered draws a sky (blue above, light below)");
        dn::ShadowSettings on = keep;
        on.on = true;
        on.ground = true;
        on.month = 6, on.day = 21, on.hours = 15;
        dn::setShadowSettings(on);
        const QImage shadowed = picture(vp, M::Rendered);
        int darker = 0;
        for (int y = 0; y < plain.height(); y += 2)
            for (int x = 0; x < plain.width(); x += 2) darker += grey(shadowed.pixel(x, y)) < grey(plain.pixel(x, y)) - 20;
        std::printf("    Rendered with shadows: %d sampled pixels darker\n", darker);
        check(darker > 300, "row 3: Rendered with Shadows on shows the shadow");
        dn::setShadowSettings(keep);
    }
    // Row 5: one object's own mode Wireframe in a Shaded view; rows 6 (Shade) and ShadeSelected in a Wireframe view.
    {
        dn::Document doc;
        const dn::ObjectId a = doc.add(boxOf(-30, -10, 0, -10, 10, 20));
        const dn::ObjectId b = doc.add(boxOf(10, -10, 0, 30, 10, 20));
        ViewportWidget vp(ViewportWidget::View::Front, QStringLiteral("Front"));
        vp.resize(640, 480);
        vp.setDocument(&doc);
        ON_BoundingBox all;
        for (const auto& o : doc.objects()) all.Union(o.geometry->BoundingBox());
        vp.zoomTo(all);
        auto at = [&](const QImage& pic, double x) {
            const QPointF s = vp.worldToScreen(ON_3dPoint(x, -10, 10));
            return pic.pixel(int(s.x()), int(s.y()));
        };
        const QImage before = picture(vp, M::Shaded);
        const QRgb bg = before.pixel(3, 3);
        check(at(before, -20) != bg && at(before, 20) != bg, "both boxes shaded in a Shaded view");
        doc.setObjectDisplayMode(a, "Wireframe");
        check(vp.modeOf(*doc.find(a)) == M::Wireframe && vp.modeOf(*doc.find(b)) == M::Shaded, "the object's own mode wins");
        const QImage own = picture(vp, M::Shaded);
        std::printf("    own mode: A %d (background %d), B %d\n", grey(at(own, -20)), grey(bg), grey(at(own, 20)));
        check(at(own, -20) == bg && at(own, 20) == at(before, 20), "row 5: only that object is a wireframe");
        doc.setObjectDisplayMode(a, "");
        // The other way: in a Wireframe view, an object of its own Shaded mode has faces.
        doc.setObjectDisplayMode(b, "Shaded");
        const QImage wire = picture(vp, M::Wireframe);
        check(at(wire, -20) == wire.pixel(3, 3) && at(wire, 20) == at(before, 20), "an object's own Shaded mode in a Wireframe view");
        doc.setObjectDisplayMode(b, "");
        // Row 6: Shade in a Wireframe view: shaded, Shade again back to Wireframe.
        vp.setDisplayMode(M::Wireframe);
        check(vp.toggleShade() && vp.displayMode() == M::Shaded && vp.shadeActive(), "row 6: Shade shades the view");
        const QImage shadedNow = picture(vp);
        check(at(shadedNow, -20) == at(before, -20), "row 6: Shade draws the faces");
        check(!vp.toggleShade() && vp.displayMode() == M::Wireframe && !vp.shadeActive(), "row 6: Shade again goes back to Wireframe");
        // ShadeSelected: only the given objects shaded in the Wireframe view.
        vp.setShadeSelected({a});
        const QImage some = picture(vp);
        check(at(some, -20) != some.pixel(3, 3) && at(some, 20) == some.pixel(3, 3), "ShadeSelected shades only the selected object");
        vp.setShadeSelected({});
        vp.setDocument(nullptr);
    }
    // Row 7: FlatShade, a sphere's faces show (Rendered: no lines across it). Along a row through the sphere the shade
    // steps from face to face instead of changing smoothly.
    {
        dn::Document doc;
        doc.add(ballOf(ON_3dPoint(0, 0, 0), 10), doc.addLayer({"blue", ON_Color(60, 110, 200), true, false}));
        ViewportWidget vp(ViewportWidget::View::Front, QStringLiteral("Front"));
        vp.resize(640, 480);
        vp.setDocument(&doc);
        vp.zoomTo(doc.objects()[0].geometry->BoundingBox());
        auto steps = [&](const QImage& pic) {
            const QPointF l = vp.worldToScreen(ON_3dPoint(-8, -10, 2)), r = vp.worldToScreen(ON_3dPoint(8, -10, 2));
            int n = 0, flatRuns = 0;
            for (int x = int(l.x()); x < int(r.x()); ++x) {
                const int d = std::abs(grey(pic.pixel(x + 1, int(l.y()))) - grey(pic.pixel(x, int(l.y()))));
                n += d >= 3;
                flatRuns += d == 0;
            }
            return std::pair<int, int>{n, flatRuns};
        };
        ViewportWidget::setFlatShade(false);
        const auto smooth = steps(picture(vp, M::Rendered));
        ViewportWidget::setFlatShade(true);
        const auto flat = steps(picture(vp, M::Rendered));
        ViewportWidget::setFlatShade(false);
        std::printf("    FlatShade: steps %d smooth, %d flat; equal neighbours %d smooth, %d flat\n", smooth.first, flat.first, smooth.second,
                    flat.second);
        check(flat.first >= smooth.first + 4 && flat.second > smooth.second, "row 7: FlatShade shows the mesh's faces");
        vp.setDocument(nullptr);
    }
    {
        // Names: the three new modes in the title menu and by name; Raytraced is not one (no renderer).
        check(ViewportWidget::displayModes().size() == 12 && ViewportWidget::displayModes()[10] == ViewportWidget::DisplayMode::Rendered, "twelve display modes (Technical, Artistic, Rendered; Balloon last, batch 18)");
        check(ViewportWidget::displayModeNamed(QStringLiteral("technical")) == M::Technical &&
                  ViewportWidget::displayModeNamed(QStringLiteral("Artistic")) == M::Artistic &&
                  ViewportWidget::displayModeNamed(QStringLiteral("rendered")) == M::Rendered,
              "Technical, Artistic, Rendered by name");
        check(!ViewportWidget::displayModeNamed(QStringLiteral("Raytraced")), "row 4: Raytraced is not a display mode here");
    }
    sdfRaymarchChecks(check);  // card 37C
}

// Card 37C (docs/commands/sdf.md): an SDF object ray-marched on the card. A sphere of radius 10 (red) seen from the
// Front with a green box in front of its right side and another behind its left side reaching into it: which object each
// pixel shows is the same as with the mesh drawn, the sphere's outline is where the field puts it, and the depth it
// writes hides and is hidden correctly. Perspective too.
void sdfRaymarchChecks(const std::function<void(bool, const char*)>& check)
{
    using M = ViewportWidget::DisplayMode;
    dn::Document doc;
    dn::SdfTree t;
    dn::SdfNode ball;
    ball.shape = dn::SdfShape::Sphere;
    ball.size = ON_3dVector(10, 10, 10);
    t.root.children.push_back(ball);
    doc.add(dn::sdfObjectMesh(t, ON_Xform::IdentityTransformation), doc.addLayer({"red", ON_Color(220, 40, 40), true, false}));
    const int green = doc.addLayer({"green", ON_Color(40, 200, 60), true, false});
    doc.add(boxOf(2, -30, -3, 20, -15, 3), green);  // in front of the right side
    doc.add(boxOf(-20, -5, -3, -2, 30, 3), green);  // behind the left side, reaching into the sphere
    auto kind = [](QRgb c) {
        if (qRed(c) > qGreen(c) + 40 && qRed(c) > qBlue(c) + 40) return 'r';
        if (qGreen(c) > qRed(c) + 40 && qGreen(c) > qBlue(c) + 40) return 'g';
        return '-';
    };
    for (const bool gpu : {true, false}) {
        dn::sdfGpuDisplay() = gpu;
        ViewportWidget vp(ViewportWidget::View::Front, QStringLiteral("Front"));
        vp.resize(640, 480);
        vp.setDocument(&doc);
        vp.zoomTo(ON_BoundingBox(ON_3dPoint(-22, -30, -12), ON_3dPoint(22, 30, 12)));
        const long before = dn::sdfGpuDrawn();
        const QImage pic = picture(vp, M::Rendered);
        auto at = [&](double x, double z) {
            const QPointF s = vp.worldToScreen(ON_3dPoint(x, -40, z));
            return kind(pic.pixel(int(s.x()), int(s.y())));
        };
        const std::string seen = {at(0, 0), at(6, 0), at(-6, 0), at(-15, 0), at(0, 9.6), at(0, 10.6), at(7.0, 7.0)};
        std::printf("    SDF %s: centre, box in front, sphere in front of box, box, inside rim, outside rim, diagonal: %s (drawn %ld)\n",
                    gpu ? "ray-marched" : "as mesh", seen.c_str(), dn::sdfGpuDrawn() - before);
        const char bg = kind(pic.pixel(3, 3));  // the background (Rendered's is bluish)
        check(seen == std::string("rgrgr") + bg + "r", gpu ? "37C: ray-marched SDF hides and is hidden as the depth says" : "37C: the mesh shows the same");
        check(gpu ? dn::sdfGpuDrawn() > before : dn::sdfGpuDrawn() == before,
              gpu ? "37C: the SDF object was ray-marched" : "37C: with the GPU display off, the mesh is drawn");
        // Lit the same way: the sphere's shade at a few points close to the mesh's (its normals face the viewer).
        static int shades[2][3];
        int k = 0;
        for (const auto& [x, z] : {std::pair{0.0, 0.0}, std::pair{-5.0, 6.0}, std::pair{4.0, -7.0}}) {
            const QPointF s = vp.worldToScreen(ON_3dPoint(x, -40, z));
            shades[gpu ? 0 : 1][k++] = grey(pic.pixel(int(s.x()), int(s.y())));
        }
        if (!gpu) {
            std::printf("    sphere shades ray-marched %d %d %d, mesh %d %d %d\n", shades[0][0], shades[0][1], shades[0][2], shades[1][0],
                        shades[1][1], shades[1][2]);
            bool close = true;
            for (int i = 0; i < 3; ++i) close = close && std::abs(shades[0][i] - shades[1][i]) <= 12;
            check(close, "37C: the ray-marched SDF is lit as its mesh is");
        }
        vp.setDocument(nullptr);
    }
    {
        dn::sdfGpuDisplay() = true;
        ViewportWidget vp(ViewportWidget::View::Perspective, QStringLiteral("Perspective"));
        vp.resize(640, 480);
        vp.setDocument(&doc);
        vp.zoomTo(ON_BoundingBox(ON_3dPoint(-22, -30, -12), ON_3dPoint(22, 30, 12)));
        const long before = dn::sdfGpuDrawn();
        const QImage pic = picture(vp, M::Rendered);
        const QPointF top = vp.worldToScreen(ON_3dPoint(0, 0, 9.0));
        check(dn::sdfGpuDrawn() > before && kind(pic.pixel(int(top.x()), int(top.y()))) == 'r', "37C: ray-marched in a perspective view");
        vp.setDocument(nullptr);
    }
}
