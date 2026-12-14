// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Viewport mapping: a point on the construction plane, sent to the screen and back, must not move.
#include <QApplication>
#include <QMouseEvent>
#include <cmath>
#include <functional>
#include <memory>
#include <utility>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <QClipboard>
#include <QElapsedTimer>
#include <QMimeData>
#include <QProcess>
#include <QStringList>
#include <QSurfaceFormat>

#include "ViewportLayout.h"
#include "ViewportWidget.h"
#include "core/NamedItems.h"
#include "core/Document.h"
#include "core/CameraMath.h"
#include "core/Layouts.h"
#include "core/GridSnap.h"

// docs/commands/display_modes_more.md (tests/test_viewport_display_more.cpp).
void displayModesMoreChecks(const std::function<void(bool, const char*)>& check);
void printDisplayChecks(const std::function<void(bool, const char*)>& check);  // test_viewport_print.cpp (files_print card)
void batchedLinesChecks(const std::function<void(bool, const char*)>& check);  // test_viewport_perf_dwg.cpp (card PERF-DWG)

static double dn_viewAngle(double mm) { return dn::viewAngleForLens(mm); }

// docs/commands/display_modes.md, section 5: pictures of each mode (drawn the way ViewCaptureToFile draws them).
static void displayModeChecks(const std::function<void(bool, const char*)>& check)
{
    using M = ViewportWidget::DisplayMode;
    auto brep = [](const ON_Brep* b) {
        std::unique_ptr<const ON_Brep> keep(b);
        return *b;
    };
    auto box = [&](double x0, double y0, double z0, double x1, double y1, double z1) {
        ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                           ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
        return brep(ON_BrepBox(c));
    };
    const ON_Brep ball = brep(ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 40, 12), 6)));
    auto picture = [&](ViewportWidget& vp, M mode) {
        vp.setDisplayMode(mode);
        ViewportWidget::CaptureOptions o;
        o.width = 640, o.height = 480;
        return vp.capture(o);
    };
    auto grey = [](QRgb c) { return (qRed(c) + qGreen(c) + qBlue(c)) / 3; };
    // Rows 1 and 2: a sphere behind a box, seen from the Front. How much of the sphere's disc differs from the picture
    // without it.
    {
        dn::Document with, without;
        for (dn::Document* d : {&with, &without}) d->add(box(-15, -10, 0, 15, 10, 25));
        with.add(ball);
        ViewportWidget a(ViewportWidget::View::Front, QStringLiteral("Front")), b(ViewportWidget::View::Front, QStringLiteral("Front"));
        for (ViewportWidget* v : {&a, &b}) v->resize(640, 480);
        a.setDocument(&with);
        b.setDocument(&without);
        a.zoomTo(with.objects()[0].geometry->BoundingBox());
        b.zoomTo(with.objects()[0].geometry->BoundingBox());
        auto seen = [&](M mode) {
            const QImage pa = picture(a, mode), pb = picture(b, mode);
            const QPointF c = a.worldToScreen(ON_3dPoint(0, 0, 12));
            const double r = QLineF(c, a.worldToScreen(ON_3dPoint(5.5, 0, 12))).length();
            int inside = 0, differ = 0;
            for (int y = int(c.y() - r); y <= int(c.y() + r); ++y)
                for (int x = int(c.x() - r); x <= int(c.x() + r); ++x) {
                    if (std::hypot(x - c.x(), y - c.y()) > r) continue;
                    ++inside;
                    differ += std::abs(grey(pa.pixel(x, y)) - grey(pb.pixel(x, y))) > 3;
                }
            return inside ? double(differ) / inside : 0.0;
        };
        const double shaded = seen(M::Shaded), ghosted = seen(M::Ghosted), xray = seen(M::XRay);
        std::printf("    sphere behind the box seen: Shaded %.2f, Ghosted %.2f, X-Ray %.2f\n", shaded, ghosted, xray);
        check(shaded < 0.01, "Shaded: the box hides the sphere");
        check(ghosted > 0.2, "row 1: Ghosted shows the sphere through the box");
        check(xray > 0.01 && xray < 0.3, "row 2: X-Ray shows the sphere's lines, not its faces");
    }
    // Row 3: Arctic, a box standing on a slab seen from the Top: white, darker in the hollow round its foot, white
    // background.
    {
        dn::Document doc;
        doc.add(box(-40, -40, -2, 40, 40, 0));
        doc.add(box(-10, -10, 0, 10, 10, 20));
        ViewportWidget vp(ViewportWidget::View::Perspective, QStringLiteral("Perspective"));
        vp.resize(640, 480);
        vp.setDocument(&doc);
        vp.zoomTo(doc.objects()[0].geometry->BoundingBox());
        const QImage pic = picture(vp, M::Arctic);
        auto at = [&](double x, double y, double z) {
            const QPointF s = vp.worldToScreen(ON_3dPoint(x, y, z));
            return pic.pixel(int(s.x()), int(s.y()));
        };
        const QRgb corner = pic.pixel(3, pic.height() - 3), far = at(-30, -30, 0), foot = at(0, -11, 0), top = at(0, 0, 20);
        std::printf("    Arctic: background %d, slab far %d, at the foot %d, top %d\n", grey(corner), grey(far), grey(foot), grey(top));
        check(grey(corner) >= 250, "row 3: Arctic draws on white");
        check(grey(far) >= 245 && grey(top) >= 240, "row 3: Arctic faces are white");
        check(grey(foot) < grey(far) - 12, "row 3: Arctic is darker in the hollow");
    }
    // Rows 4 and 5: Monochrome, objects on layers of different colours are one grey; Pen, white faces and a thick black
    // outline.
    {
        dn::Document doc;
        const int red = doc.addLayer({"red", ON_Color(220, 30, 30), true, false});
        const int blue = doc.addLayer({"blue", ON_Color(30, 30, 220), true, false});
        doc.add(box(-30, -10, 0, -10, 10, 20), red);
        doc.add(box(10, -10, 0, 30, 10, 20), blue);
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
        const QImage mono = picture(vp, M::Monochrome);
        const QRgb a = at(mono, -20, 10), b = at(mono, 20, 10), edgeA = at(mono, -30, 10), edgeB = at(mono, 30, 10);
        check(a == b && qRed(a) == qGreen(a) && qGreen(a) == qBlue(a), "row 4: Monochrome faces one neutral grey");
        auto darkest = [&](const QImage& pic, double x, double z, bool across) {
            int d = 255;
            const QPointF s = vp.worldToScreen(ON_3dPoint(x, -10, z));
            for (int k = -3; k <= 3; ++k)
                d = std::min(d, grey(pic.pixel(int(s.x()) + (across ? k : 0), int(s.y()) + (across ? 0 : k))));
            return d;
        };
        (void)edgeA, (void)edgeB;
        std::printf("    Monochrome: faces %d %d, lines %d %d\n", grey(a), grey(b), darkest(mono, -30, 10, true), darkest(mono, 30, 10, true));
        // The darkest pixel across each box's side: dark and neutral (not the layer's red or blue).
        auto inkAt = [&](const QImage& pic, double x) {
            const QPointF s = vp.worldToScreen(ON_3dPoint(x, -10, 10));
            QRgb best = qRgb(255, 255, 255);
            for (int k = -3; k <= 3; ++k)
                if (grey(pic.pixel(int(s.x()) + k, int(s.y()))) < grey(best)) best = pic.pixel(int(s.x()) + k, int(s.y()));
            return best;
        };
        const QRgb la = inkAt(mono, -30), lb = inkAt(mono, 30);
        check(grey(la) < 120 && grey(lb) < 120 && std::abs(qRed(la) - qBlue(la)) < 12 && std::abs(qRed(lb) - qBlue(lb)) < 12,
              "row 4: Monochrome lines black, whatever the layer");
        const QImage pen = picture(vp, M::Pen);
        check(grey(at(pen, -20, 10)) == 255 && grey(at(pen, 20, 10)) == 255, "row 5: Pen faces white");
        check(grey(pen.pixel(3, 3)) >= 250, "row 5: Pen draws on white");
        // The outline across the box's left side: how many pixels of ink.
        const QPointF s = vp.worldToScreen(ON_3dPoint(-30, -10, 10));
        int ink = 0;
        for (int k = -6; k <= 6; ++k) ink += grey(pen.pixel(int(s.x()) + k, int(s.y()))) < 100;
        std::printf("    Pen outline %d pixels across\n", ink);
        check(darkest(pen, -30, 10, true) < 40 && ink >= 2, "row 5: Pen outline black and thick");
    }
    {
        // Names, as typed and as shown in the title menu.
        check(ViewportWidget::displayModeNamed(QStringLiteral("xray")) == M::XRay &&
                  ViewportWidget::displayModeNamed(QStringLiteral("X-Ray")) == M::XRay &&
                  ViewportWidget::displayModeNamed(QStringLiteral("pen")) == M::Pen && !ViewportWidget::displayModeNamed(QStringLiteral("Raytraced")),
              "display modes by name");
        // Technical, Artistic and Rendered came after Sketch (docs/commands/display_modes_more.md).
        check(ViewportWidget::displayModes().size() == 12 && ViewportWidget::displayModes()[7] == M::Sketch, "the display modes in the title menu (Sketch eighth)");
        check(ViewportWidget::displayModeNamed(QStringLiteral("sketch")) == ViewportWidget::DisplayMode::Sketch, "Sketch by name");
    }
}

// docs/commands/iso_views_capture.md, rows 5 (and the capture side of 6): a picture needs OpenGL, which the offscreen
// platform the other checks use does not have, so these run in a child process of this program on the usual platform
// (no window is shown).
static int captureChecks()
{
    int failed = 0, checks = 0;
    auto check = [&](bool ok, const char* what) {
        ++checks;
        if (!ok) {
            ++failed;
            std::printf("  FAIL %s\n", what);
        }
    };
    dn::Document doc;
    // A line across the Top view at y = 10, and one down it at x = -20.
    doc.add(ON_LineCurve(ON_3dPoint(-60, 10, 0), ON_3dPoint(60, 10, 0)));
    doc.add(ON_LineCurve(ON_3dPoint(-20, -30, 0), ON_3dPoint(-20, 30, 0)));
    ViewportWidget vp(ViewportWidget::View::Top, QStringLiteral("Top"));
    vp.resize(640, 480);
    vp.setDocument(&doc);
    ViewportWidget::CaptureOptions o;
    o.width = 1920, o.height = 1080, o.scale = 2;
    QString why;
    const QImage big = vp.capture(o, &why);
    check(!big.isNull(), "capture drew a picture");
    if (const char* dump = std::getenv("DN_CAPTURE_DUMP")) big.save(QString::fromLocal8Bit(dump));
    if (big.isNull()) std::printf("    (%s)\n", qPrintable(why));
    check(big.width() == 3840 && big.height() == 2160, "1920 x 1080 at Scale 2 is 3840 x 2160");
    // Where the lines should be: the screen view widened about its middle (k = min(1920/640, 1080/480) = 2.25), times 2.
    const double k = ViewportWidget::captureZoom(QSize(640, 480), QSize(1920, 1080));
    check(std::abs(k - 2.25) < 1e-12, "the view grows by the smaller ratio");
    auto mapped = [&](const ON_3dPoint& p, int scale) {
        const QPointF s = vp.worldToScreen(p) - QPointF(320, 240);
        return QPointF((960 + s.x() * k) * scale, (540 + s.y() * k) * scale);
    };
    auto dark = [](QRgb c) { return qRed(c) + qGreen(c) + qBlue(c) < 200; };
    // How much ink a line leaves across a column (or row) near the expected place: the darkening summed, in pixels of
    // full black (a line twice as thick leaves twice as much), and where the darkest pixel is.
    auto thickness = [&](const QImage& img, const QPointF& at, bool vertical) {
        double ink = 0, darkest = 0;
        int where = 99;
        for (int d = -12; d <= 12; ++d) {
            const int x = vertical ? int(at.x()) + d : int(at.x()), y = vertical ? int(at.y()) : int(at.y()) + d;
            if (x < 0 || y < 0 || x >= img.width() || y >= img.height()) continue;
            const QRgb c = img.pixel(x, y);
            const double dark = std::max(0.0, (158 + 163 + 170 - qRed(c) - qGreen(c) - qBlue(c)) / double(158 + 163 + 170));
            ink += dark;
            if (dark > darkest) darkest = dark, where = d;
        }
        return std::pair<double, int>{ink, where};
    };
    if (!big.isNull()) {
        const auto [h2, at2] = thickness(big, mapped(ON_3dPoint(30, 10, 0), 2), false);
        const auto [v2, atv2] = thickness(big, mapped(ON_3dPoint(-20, 20, 0), 2), true);
        check(h2 > 0.5 && std::abs(at2) <= 4 && v2 > 0.5 && std::abs(atv2) <= 4, "the lines are where the screen view puts them");
        o.scale = 1;
        const QImage small = vp.capture(o);
        const auto [h1, at1] = thickness(small, mapped(ON_3dPoint(30, 10, 0), 1), false);
        check(h1 > 0.5 && std::abs(h2 / h1 - 2) < 0.25, "lines twice as thick at Scale 2 (not thinner)");
        // Grid off by default: the background between the lines is plain.
        const QPointF bg = mapped(ON_3dPoint(37, -23, 0), 2);
        const QRgb c = big.pixel(int(bg.x()), int(bg.y()));
        check(qRed(c) == 158 && qGreen(c) == 163 && qBlue(c) == 170, "no grid unless asked");
        o.grid = true;
        const QImage withGrid = vp.capture(o);
        int differ = 0;
        for (int x = 0; x < withGrid.width(); x += 3) differ += withGrid.pixel(x, 50) != small.pixel(x, 50);
        check(differ > 0, "DrawGrid draws it");
        o.grid = false;
        o.transparent = true;
        o.scale = 2;
        const QImage see = vp.capture(o);
        const QPointF on = mapped(ON_3dPoint(30, 10, 0), 2);
        int lineAlpha = 0;
        for (int d = -3; d <= 3; ++d) lineAlpha = std::max(lineAlpha, qAlpha(see.pixel(int(on.x()), int(on.y()) + d)));
        check(see.hasAlphaChannel() && qAlpha(see.pixel(5, 5)) == 0 && lineAlpha > 240,
              "TransparentBackground: clear round the model, the line opaque");
        // The picture on the clipboard data, as an image and as PNG.
        QMimeData* data = ViewportWidget::clipboardData(small);
        QImage back;
        back.loadFromData(data->data(QStringLiteral("image/png")), "PNG");
        check(data->hasImage() && back.size() == small.size(), "the clipboard data is the picture");
        delete data;
    }
    displayModeChecks(check);
    displayModesMoreChecks(check);
    printDisplayChecks(check);
    batchedLinesChecks(check);
    // A Perspective view widened to a wider shape keeps its lens: the screen view's height grows by k.
    std::printf("%s viewport_capture (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
    return failed;
}

int main(int argc, char** argv)
{
    if (argc > 1 && !std::strcmp(argv[1], "--capture")) {
        QSurfaceFormat format;  // as the app sets it (src/main.cpp)
        format.setVersion(4, 1);
        format.setProfile(QSurfaceFormat::CoreProfile);
        format.setSamples(4);
        format.setDepthBufferSize(24);
        QSurfaceFormat::setDefaultFormat(format);
        QApplication app(argc, argv);
        return captureChecks() ? 1 : 0;
    }
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    int failed = 0, checks = 0;
    using V = ViewportWidget::View;
    for (V view : {V::Top, V::Front, V::Right, V::Perspective}) {
        ViewportWidget vp(view, QStringLiteral("test"));
        vp.resize(640, 480);
        const ON_Plane& pl = vp.cplane();
        for (double u : {-37.5, 0.0, 12.25}) {
            for (double v : {-8.0, 0.5, 41.0}) {
                const ON_3dPoint p = pl.PointAt(u, v);
                const ON_3dPoint back = vp.screenToCPlane(vp.worldToScreen(p));
                ++checks;
                if (!(back.DistanceTo(p) < 1e-9)) {
                    ++failed;
                    std::printf("  FAIL view %d (%g,%g): off by %g\n", int(view), u, v, back.DistanceTo(p));
                }
            }
        }
    }
    {
        // macOS sends Control-click as a right click: it must act as a left click with Control held (take
        // out of the selection), not as Enter / repeat the last command (which could repeat Delete).
        ViewportWidget vp(V::Top, QStringLiteral("t"));
        vp.resize(640, 480);
        int clicks = 0, enters = 0;
        Qt::KeyboardModifiers seen;
        QObject::connect(&vp, &ViewportWidget::clicked, [&](ViewportWidget*, const QPointF&, const ON_3dPoint&, Qt::KeyboardModifiers m) {
            ++clicks;
            seen = m;
        });
        QObject::connect(&vp, &ViewportWidget::enterPressed, [&] { ++enters; });
        const QPointF at(300, 300);
        QMouseEvent press(QEvent::MouseButtonPress, at, vp.mapToGlobal(at), Qt::RightButton, Qt::RightButton, Qt::MetaModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, at, vp.mapToGlobal(at), Qt::RightButton, Qt::NoButton, Qt::MetaModifier);
        QCoreApplication::sendEvent(&vp, &press);
        QCoreApplication::sendEvent(&vp, &release);
        ++checks;
        if (!(clicks == 1 && enters == 0 && (seen & Qt::MetaModifier))) {
            ++failed;
            std::printf("  FAIL control-click: clicks=%d enters=%d\n", clicks, enters);
        }
        // A plain right click is still Enter.
        QMouseEvent rp(QEvent::MouseButtonPress, at, vp.mapToGlobal(at), Qt::RightButton, Qt::RightButton, Qt::NoModifier);
        QMouseEvent rr(QEvent::MouseButtonRelease, at, vp.mapToGlobal(at), Qt::RightButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&vp, &rp);
        QCoreApplication::sendEvent(&vp, &rr);
        ++checks;
        if (!(clicks == 1 && enters == 1)) {
            ++failed;
            std::printf("  FAIL plain right click: clicks=%d enters=%d\n", clicks, enters);
        }
    }
    // Perspective after turning the camera: the round trip must still hold.
    for (auto [dx, dy] : {std::pair{0.0, 0.0}, {120.0, -40.0}, {-300.0, 60.0}}) {
        ViewportWidget vp(V::Perspective, QStringLiteral("p"));
        vp.resize(640, 480);
        vp.orbit(dx, dy);
        for (double u : {-20.0, 3.5, 40.0})
            for (double v : {-15.0, 0.0, 25.0}) {
                const ON_3dPoint p = vp.cplane().PointAt(u, v);
                const ON_3dPoint back = vp.screenToCPlane(vp.worldToScreen(p));
                ++checks;
                if (!(back.DistanceTo(p) < 1e-7)) {
                    ++failed;
                    std::printf("  FAIL perspective orbit (%g,%g) at (%g,%g): off by %g\n", dx, dy, u, v, back.DistanceTo(p));
                }
            }
    }
    {
        // Default perspective: +x runs to the lower right, +y to the upper right, +z up.
        ViewportWidget vp(V::Perspective, QStringLiteral("p"));
        vp.resize(640, 480);
        const QPointF o = vp.worldToScreen(ON_3dPoint::Origin);
        const QPointF x = vp.worldToScreen(ON_3dPoint(10, 0, 0)) - o;
        const QPointF y = vp.worldToScreen(ON_3dPoint(0, 10, 0)) - o;
        const QPointF z = vp.worldToScreen(ON_3dPoint(0, 0, 10)) - o;
        ++checks;
        if (!(x.x() > 0 && x.y() > 0 && y.x() > 0 && y.y() < 0 && z.y() < 0 && std::abs(z.x()) < 1e-6)) {
            ++failed;
            std::printf("  FAIL perspective orientation\n");
        }
        // Nearer things look bigger: a unit step close to the camera spans more pixels than far away.
        const double nearLen = std::hypot((vp.worldToScreen(ON_3dPoint(0, -40, 0)) - vp.worldToScreen(ON_3dPoint(1, -40, 0))).x(), 0.0);
        const double farLen = std::hypot((vp.worldToScreen(ON_3dPoint(0, 40, 0)) - vp.worldToScreen(ON_3dPoint(1, 40, 0))).x(), 0.0);
        ++checks;
        if (!(nearLen > farLen)) {
            ++failed;
            std::printf("  FAIL perspective foreshortening %g vs %g\n", nearLen, farLen);
        }
    }
    // Orientation: in Top, +x is to the right and +y is up; in Front, +z is up; in Right, +y is to the right.
    auto dir = [](V view, const ON_3dVector& w) {
        ViewportWidget vp(view, QStringLiteral("t"));
        vp.resize(640, 480);
        return vp.worldToScreen(ON_3dPoint::Origin + w) - vp.worldToScreen(ON_3dPoint::Origin);
    };
    struct { V view; ON_3dVector w; bool right; bool up; } cases[] = {
        {V::Top, ON_3dVector::XAxis, true, false}, {V::Top, ON_3dVector::YAxis, false, true},
        {V::Front, ON_3dVector::XAxis, true, false}, {V::Front, ON_3dVector::ZAxis, false, true},
        {V::Right, ON_3dVector::YAxis, true, false}, {V::Right, ON_3dVector::ZAxis, false, true},
    };
    for (const auto& c : cases) {
        const QPointF d = dir(c.view, c.w);
        ++checks;
        const bool ok = c.right ? (d.x() > 0 && std::abs(d.y()) < 1e-9) : (d.y() < 0 && std::abs(d.x()) < 1e-9);
        if (!ok) {
            ++failed;
            std::printf("  FAIL orientation view %d: (%g,%g)\n", int(c.view), d.x(), d.y());
        }
    }
    // View commands (docs/commands/view_navigation.md).
    auto check = [&](bool ok, const char* what) {
        ++checks;
        if (!ok) {
            ++failed;
            std::printf("  FAIL view commands: %s\n", what);
        }
    };
    {
        ViewportWidget vp(V::Top, QStringLiteral("Top"));
        vp.resize(640, 480);
        const ON_3dPoint p(10, 5, 0);
        const QPointF at0 = vp.worldToScreen(p);
        // 3: zoom by 2 about the middle: a point's distance from the middle doubles.
        vp.zoomBy(2);
        const QPointF mid(320, 240), at1 = vp.worldToScreen(p);
        check(std::abs(std::hypot(at1.x() - mid.x(), at1.y() - mid.y()) - 2 * std::hypot(at0.x() - mid.x(), at0.y() - mid.y())) < 1e-6, "zoom by 2");
        // 1: back and forward.
        check(vp.stepView(-1) && (vp.worldToScreen(p) - at0).manhattanLength() < 1e-9, "UndoView");
        check(vp.stepView(1) && (vp.worldToScreen(p) - at1).manhattanLength() < 1e-9, "RedoView");
        check(!vp.stepView(1), "nothing to go forward to");
        // 2: a window round two points fills the view with it.
        const QPointF a = vp.worldToScreen(ON_3dPoint(0, 0, 0)), b = vp.worldToScreen(ON_3dPoint(20, 10, 0));
        vp.zoomToRect(QRectF(a, b));
        const QPointF a2 = vp.worldToScreen(ON_3dPoint(0, 0, 0)), b2 = vp.worldToScreen(ON_3dPoint(20, 10, 0));
        check(std::abs(std::abs(b2.x() - a2.x()) - 640) < 1e-6 && std::abs((a2.x() + b2.x()) / 2 - 320) < 1e-6 && std::abs((a2.y() + b2.y()) / 2 - 240) < 1e-6,
              "zoom window");
        // 5: SetView Front in this viewport: the title, the view and the construction plane.
        check(vp.setNamedView(QStringLiteral("front")) && vp.title() == "Front" && vp.view() == V::Front, "SetView Front");
        check(std::abs(std::abs(vp.cplane().zaxis.y) - 1) < 1e-12 && std::abs(vp.viewPlane().zaxis.y + 1) < 1e-12, "Front's planes");
        // Back: from the other side.
        check(vp.setNamedView(QStringLiteral("back")) && vp.viewPlane().zaxis.y > 0.999, "SetView Back");
        // 6: a CPlane tilted 45 degrees about x, then Plan: a circle on it is drawn round.
        vp.setNamedView(QStringLiteral("top"));
        const double c = std::cos(ON_PI / 4);
        vp.setCPlane(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector(0, c, c)));
        auto roundness = [&] {
            double lo = 1e300, hi = 0;
            const QPointF m = vp.worldToScreen(vp.cplane().origin);
            for (int k = 0; k < 16; ++k) {
                const QPointF q = vp.worldToScreen(vp.cplane().PointAt(10 * std::cos(k * ON_PI / 8), 10 * std::sin(k * ON_PI / 8)));
                const double r = std::hypot(q.x() - m.x(), q.y() - m.y());
                lo = std::min(lo, r), hi = std::max(hi, r);
            }
            return lo / hi;
        };
        check(roundness() < 0.8, "the tilted circle looks oval before Plan");
        vp.plan();
        check(roundness() > 0.999 && vp.title() == "Top*", "Plan: round, and the title marked");
        // 9: turning a parallel view marks it; SetView puts it back.
        vp.setNamedView(QStringLiteral("top"));
        vp.rotateView(40, 0);
        check(vp.title() == "Top*", "RotateView marks the title");
        // 7: 4View's reset: back to the view it was made with.
        vp.resetView();
        check(vp.title() == "Top" && vp.view() == V::Top && std::abs(vp.cplane().zaxis.z - 1) < 1e-12, "4View reset");
    }
    {
        // 10: the Perspective camera turned 15 degrees; Plan from above a tilted plane.
        ViewportWidget vp(V::Perspective, QStringLiteral("Perspective"));
        vp.resize(640, 480);
        ON_3dPoint e0, e1;
        ON_3dVector f0, f1, u;
        double focal = 0;
        vp.cameraFrame(e0, f0, u, focal);
        vp.rotateCamera(-15, 0);
        vp.cameraFrame(e1, f1, u, focal);
        const ON_3dVector h0(f0.x, f0.y, 0), h1(f1.x, f1.y, 0);
        check(std::abs(ON_3dVector::Angle(h0, h1) * 180 / ON_PI - 15) < 1e-6, "RotateCamera 15 degrees");
        vp.setCPlane(ON_Plane(ON_3dPoint(5, 5, 0), ON_3dVector::XAxis, ON_3dVector(0, std::cos(0.5), std::sin(0.5))));
        vp.plan();
        vp.cameraFrame(e1, f1, u, focal);
        check((f1 + vp.cplane().zaxis).Length() < 1e-9, "Plan in Perspective looks down the CPlane's normal");
    }

    {
        // docs/commands/iso_views_capture.md row 1: Isometric SW in Perspective: parallel, axes equally long, titled.
        ViewportWidget vp(V::Perspective, QStringLiteral("Perspective"));
        vp.resize(640, 480);
        vp.commitView();
        const QPointF before = vp.worldToScreen(ON_3dPoint::Origin);
        check(vp.setIsometric(QStringLiteral("southwest")), "Isometric SW");
        check(vp.view() != V::Perspective && vp.title() == u"Southwest", "parallel, titled Southwest");
        auto length = [&](const ON_3dVector& a) {
            const QPointF d = vp.worldToScreen(ON_3dPoint::Origin + 10 * a) - vp.worldToScreen(ON_3dPoint::Origin);
            return std::hypot(d.x(), d.y());
        };
        const double lx = length(ON_3dVector::XAxis), ly = length(ON_3dVector::YAxis), lz = length(ON_3dVector::ZAxis);
        check(lx > 0 && std::abs(lx - ly) < 1e-9 && std::abs(lx - lz) < 1e-9, "the three axes equally long on the screen");
        check(QLineF(before, vp.worldToScreen(ON_3dPoint::Origin)).length() < 1e-6, "the middle of the view stays");
        // From the south-west: x goes right and away, y left and away, z straight up.
        const QPointF o = vp.worldToScreen(ON_3dPoint::Origin);
        const QPointF x = vp.worldToScreen(ON_3dPoint(10, 0, 0)) - o, y = vp.worldToScreen(ON_3dPoint(0, 10, 0)) - o,
                      z = vp.worldToScreen(ON_3dPoint(0, 0, 10)) - o;
        check(x.x() > 0 && x.y() < 0 && y.x() < 0 && y.y() < 0 && std::abs(z.x()) < 1e-9 && z.y() < 0,
              "SW: x up to the right, y up to the left, z straight up");
        check(vp.cplane().zaxis.z > 1 - 1e-12, "the construction plane is the world's Top");
        // Row 2: each corner, the direction right; UndoView back step by step.
        struct Corner {
            const char* name;
            int sx, sy;
        };
        for (const Corner& c : {Corner{"northeast", 1, 1}, Corner{"northwest", -1, 1}, Corner{"southeast", 1, -1}}) {
            vp.setIsometric(QString::fromLatin1(c.name));
            // The viewer is up at (sx, sy, 1): that direction points straight out of the screen (projects to a point).
            const QPointF d = vp.worldToScreen(ON_3dPoint(c.sx * 10, c.sy * 10, 10)) - vp.worldToScreen(ON_3dPoint::Origin);
            check(std::hypot(d.x(), d.y()) < 1e-9, c.name);
            check(vp.title().toLower() == QString::fromLatin1(c.name), "titled with the corner");
        }
        check(vp.stepView(-1) && vp.title() == u"Northwest", "UndoView: back to Northwest");
        check(vp.stepView(-1) && vp.stepView(-1) && vp.title() == u"Southwest", "UndoView: back to Southwest");
        check(vp.stepView(-1) && vp.view() == V::Perspective && vp.title() == u"Perspective", "UndoView: back to Perspective");
        check(!vp.setIsometric(QStringLiteral("north")), "no such corner");
    }
    {
        // docs/commands/sketch_menu_mode.md row 5: I turns Perspective into an axonometric view from its corner, and back.
        ViewportWidget vp(V::Perspective, QStringLiteral("Perspective"));
        vp.resize(640, 480);
        const auto before = vp.viewState();
        check(vp.toggleSketchProjection() && vp.view() != V::Perspective, "I: axonometric");
        check(vp.title() == u"Southeast", "from the corner the camera looked from (the default view: south-east)");
        check(vp.toggleSketchProjection() && vp.view() == V::Perspective, "I again: perspective");
        const auto after = vp.viewState();
        check(std::abs(after.yaw - before.yaw) < 1e-9 && std::abs(after.pitch - before.pitch) < 1e-9 &&
                  std::abs(after.distance - before.distance) < 1e-9,
              "the same perspective as before");
    }
    {
        // Row 3: OneView leaves one viewport; 4View brings the four back. CloseViewport keeps the last one.
        ViewportLayout l;
        l.oneView(1);
        int shown = 0;
        for (int i = 0; i < 4; ++i) shown += l.visible(i);
        check(shown == 1 && l.visible(1), "OneView: only the active one");
        l.toggleMaximize(1);
        l.toggleMaximize(1);
        shown = 0;
        for (int i = 0; i < 4; ++i) shown += l.visible(i);
        check(shown == 1, "maximize and back does not bring closed ones back");
        check(!l.close(1), "CloseViewport refuses the last one");
        l.fourView();
        shown = 0;
        for (int i = 0; i < 4; ++i) shown += l.visible(i);
        check(shown == 4, "4View: all four");
        check(l.close(2) && !l.visible(2) && l.openCount() == 3 && l.firstOpen() == 0, "CloseViewport closes one");
    }
    {
        // docs/commands/panels_named.md, row 3 (the window's part): a snapshot's views and display modes, written into the
        // file's text and read back, put the viewports back; ShowObjectSnapsUnderCursor.
        ViewportWidget persp(V::Perspective, QStringLiteral("Perspective"));
        ViewportWidget front(V::Front, QStringLiteral("Front"));
        for (ViewportWidget* v : {&persp, &front}) v->resize(640, 480);
        persp.rotateCamera(31, -17);
        persp.zoomBy(1.4);
        persp.commitView();
        front.zoomBy(2.0);
        front.setDisplayMode(ViewportWidget::DisplayMode::Shaded);
        ON_3dPoint eye0, eye;
        ON_3dVector fwd0, up0, fwd, up;
        double focal0 = 0, focal = 0;
        persp.cameraFrame(eye0, fwd0, up0, focal0);
        const ON_3dPoint probe(13, -4, 21);
        const QPointF before = front.worldToScreen(probe);
        dn::Snapshot snap;
        snap.name = "汇报";
        for (ViewportWidget* v : {&persp, &front}) {
            snap.views.push_back(v->namedView(v->title()));
            snap.displayModes.push_back(ViewportWidget::displayModeName(v->displayMode()).toStdString());
        }
        const std::vector<dn::Snapshot> read = dn::decodeSnapshots(dn::encodeSnapshots({snap}));
        check(read.size() == 1 && read[0].views.size() == 2 && read[0].displayModes == snap.displayModes, "snapshot: views and modes in the file's text");
        const double dist = persp.viewState().distance;
        persp.rotateCamera(-80, 25);
        persp.commitView();
        front.setNamedView(QStringLiteral("Top"));
        front.setDisplayMode(ViewportWidget::DisplayMode::Wireframe);
        ViewportWidget* vps[2] = {&persp, &front};
        for (int i = 0; i < 2; ++i) {
            vps[i]->applyNamedView(read[0].views[size_t(i)], false);
            if (const auto m = ViewportWidget::displayModeNamed(QString::fromStdString(read[0].displayModes[size_t(i)]))) vps[i]->setDisplayMode(*m);
        }
        persp.cameraFrame(eye, fwd, up, focal);
        check(eye.DistanceTo(eye0) < 1e-6 * dist && (fwd - fwd0).Length() < 1e-9 && (up - up0).Length() < 1e-9,
              "row 3: the snapshot's perspective view back");
        check(QLineF(before, front.worldToScreen(probe)).length() < 1e-6 && front.title() == u"Front" &&
                  front.displayMode() == ViewportWidget::DisplayMode::Shaded,
              "row 3: the snapshot's Front view and its Shaded mode back");
        // ShowObjectSnapsUnderCursor: on by default; off, the snap's name is not written beside the marker.
        check(ViewportWidget::snapNamesShown(), "ShowObjectSnapsUnderCursor on by default");
        front.setSnapMarker(ON_3dPoint(1, 2, 3), QStringLiteral("End"));
        check(front.snapLabelShown(), "a snap's name beside the cursor");
        ViewportWidget::setSnapNamesShown(false);
        check(!front.snapLabelShown(), "ShowObjectSnapsUnderCursor off: no name");
        ViewportWidget::setSnapNamesShown(true);
    }
    {
        // docs/commands/named_views.md, row 1: a view saved, the view turned away, restored: the camera where it was.
        ViewportWidget vp(V::Perspective, QStringLiteral("Perspective"));
        vp.resize(640, 480);
        vp.rotateCamera(23, -11);
        vp.zoomBy(1.7);
        vp.commitView();
        ON_3dPoint eye0;
        ON_3dVector fwd0, up0;
        double focal0 = 0;
        vp.cameraFrame(eye0, fwd0, up0, focal0);
        const ON_3dmView saved = vp.namedView(QStringLiteral("A"));
        check(saved.m_vp.IsPerspectiveProjection() && QString::fromWCharArray(static_cast<const wchar_t*>(saved.m_name)) == u"A",
              "NamedView: a perspective 3dm view, named");
        const double dist = vp.viewState().distance;
        vp.rotateCamera(-70, 30);
        vp.zoomBy(0.3);
        vp.commitView();
        const int history = vp.viewHistorySize();
        vp.applyNamedView(saved, false);
        ON_3dPoint eye;
        ON_3dVector fwd, up;
        double focal = 0;
        vp.cameraFrame(eye, fwd, up, focal);
        check(eye.DistanceTo(eye0) < 1e-6 * dist && (fwd - fwd0).Length() < 1e-9 && (up - up0).Length() < 1e-9,
              "row 1: NamedView Restore puts the camera back (within 1e-6 of the distance)");
        check(vp.viewHistorySize() == history + 1 && vp.stepView(-1), "the restore is one step on the view history (UndoView)");
        // Animated: over 0.3 s, ending at the same place.
        vp.applyNamedView(saved, true);
        check(vp.animating(), "Animate: the change runs over a while");
        QElapsedTimer clock;
        clock.start();
        while (vp.animating() && clock.elapsed() < 3000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        vp.cameraFrame(eye, fwd, up, focal);
        check(!vp.animating() && clock.elapsed() >= 250 && eye.DistanceTo(eye0) < 1e-6 * dist, "Animate: done in about 0.3 s, where it was saved");
        // A perspective view restored in a Top view makes it a Perspective view.
        ViewportWidget top(V::Top, QStringLiteral("Top"));
        top.resize(640, 480);
        top.applyNamedView(saved, false);
        top.cameraFrame(eye, fwd, up, focal);
        check(top.view() == V::Perspective && eye.DistanceTo(eye0) < 1e-6 * dist, "a perspective view put on Top: Perspective");
        // A parallel one: Front, panned and zoomed, back the same after the view changed.
        ViewportWidget front(V::Front, QStringLiteral("Front"));
        front.resize(640, 480);
        front.zoomBy(2.5);
        front.zoomToRect(QRectF(100, 80, 200, 150));
        const ON_3dPoint probe(13, -4, 21);
        const QPointF before = front.worldToScreen(probe);
        const ON_3dmView plan = front.namedView(QStringLiteral("F"));
        front.setNamedView(QStringLiteral("Top"));
        front.zoomBy(0.4);
        front.applyNamedView(plan, false);
        const QPointF after = front.worldToScreen(probe);
        check(plan.m_vp.IsParallelProjection() && QLineF(before, after).length() < 1e-6 && front.title() == u"Front",
              "a parallel named view: the same direction, place and size (titled Front)");
        // A view from another program with a different lens: its middle and direction kept, all it showed in view.
        ON_3dmView wide = saved;
        double l, r, b, t, n, f;
        wide.m_vp.GetFrustum(&l, &r, &b, &t, &n, &f);
        wide.m_vp.SetFrustum(2 * l, 2 * r, 2 * b, 2 * t, n, f);
        vp.applyNamedView(wide, false);
        vp.cameraFrame(eye, fwd, up, focal);
        // The lens is taken over (docs/commands/camera_views.md): half as long, from the same place.
        check((fwd - fwd0).Length() < 1e-9 && std::abs(vp.viewState().distance - dist) < 1e-6 * dist &&
                  std::abs(vp.lensLength() - 25) < 1e-6,
              "a wider lens: the same line of sight and place, the lens taken over (25 mm)");
    }
    {
        // Row 4: Zoom1To1, a 50 mm line measures 50 mm on the screen (here at a screen of 4 pixels per mm).
        for (V view : {V::Top, V::Perspective}) {
            ViewportWidget vp(view, QStringLiteral("t"));
            vp.resize(640, 480);
            const double perMm = 4.0;
            vp.zoomToScale(perMm * ON::UnitScale(ON::LengthUnitSystem::Millimeters, ON::LengthUnitSystem::Millimeters));
            const QPointF a = vp.worldToScreen(ON_3dPoint(-25, 0, 0)), b = vp.worldToScreen(ON_3dPoint(25, 0, 0));
            const double mm = QLineF(a, b).length() / perMm;
            check(view == V::Top ? std::abs(mm - 50) < 1e-9 : std::abs(vp.pixelsPerUnit() - perMm) < 1e-9, "Zoom1To1 1 mm to 1 mm");
            // A model in centimetres: 1 cm shows as 10 mm.
            vp.zoomToScale(perMm * ON::UnitScale(ON::LengthUnitSystem::Centimeters, ON::LengthUnitSystem::Millimeters));
            check(std::abs(vp.pixelsPerUnit() - 40) < 1e-9, "Zoom1To1 in centimetres");
        }
        ViewportWidget vp(V::Top, QStringLiteral("t"));
        check(vp.screenPixelsPerMm() >= 0, "screen density read");
    }

    // 2026-11-22, the user: after a zoom window in Perspective the view still turned about the old centre. The new
    // target lies on the geometry inside the window, not at the old target's depth.
    {
        dn::Document doc;
        ON_3dPoint c[8] = {ON_3dPoint(300, 400, 0), ON_3dPoint(320, 400, 0), ON_3dPoint(320, 420, 0), ON_3dPoint(300, 420, 0),
                           ON_3dPoint(300, 400, 20), ON_3dPoint(320, 400, 20), ON_3dPoint(320, 420, 20), ON_3dPoint(300, 420, 20)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        doc.add(*b);
        ViewportWidget vp(V::Perspective, QStringLiteral("Perspective"));
        vp.resize(800, 500);
        vp.setDocument(&doc);
        vp.zoomTo(ON_BoundingBox(ON_3dPoint(-50, -50, 0), ON_3dPoint(400, 450, 40)));
        const ON_3dPoint before = vp.targetPoint();
        double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
        for (const ON_3dPoint& q : c) {
            const QPointF p = vp.worldToScreen(q);
            x0 = std::min(x0, p.x()), y0 = std::min(y0, p.y()), x1 = std::max(x1, p.x()), y1 = std::max(y1, p.y());
        }
        const QRectF around(QPointF(x0, y0), QPointF(x1, y1));
        vp.zoomToRect(around);
        const ON_3dPoint after = vp.targetPoint();
        const double toBox = after.DistanceTo(ON_3dPoint(310, 410, 10));
        std::printf("    zoom window: target %.1f from the box's centre (it was %.1f)\n", toBox, before.DistanceTo(ON_3dPoint(310, 410, 10)));
        check(toBox < 20, "zoom window in Perspective: the new target is on the box inside the window");
        const QPointF mid = vp.worldToScreen(ON_3dPoint(310, 410, 10));
        check(std::abs(mid.x() - 400) < 60 && std::abs(mid.y() - 250) < 60, "zoom window in Perspective: the box is in the middle");
    }
    {
        // docs/commands/camera_views.md
        using V = ViewportWidget::View;
        ViewportWidget vp(V::Perspective, QStringLiteral("Perspective"));
        vp.resize(800, 500);
        check(std::abs(vp.lensLength() - 50) < 1e-12, "camera: the lens is 50 mm to start with");
        // The focal length in pixels: 50 / 12 times half the shorter side.
        ON_3dPoint eye;
        ON_3dVector fwd, up;
        double focal = 0;
        vp.cameraFrame(eye, fwd, up, focal);
        check(std::abs(focal - 50.0 / 12.0 * 250) < 1e-9, "camera: 35 mm equivalent (half the shorter side is 12 mm)");
        // Row 1: a 24 mm lens shows more, a 100 mm one less; the middle stays.
        const ON_3dPoint target = vp.targetPoint();
        const ON_3dPoint off = target + ON_3dVector(10, 0, 0);
        const QPointF mid = vp.worldToScreen(target), at50 = vp.worldToScreen(off);
        vp.setLensLength(24);
        const QPointF at24 = vp.worldToScreen(off);
        vp.setLensLength(100);
        const QPointF at100 = vp.worldToScreen(off);
        check(QLineF(vp.worldToScreen(target), mid).length() < 1e-6, "lens: the middle stays");
        check(QLineF(at24, mid).length() < QLineF(at50, mid).length() && QLineF(at100, mid).length() > QLineF(at50, mid).length(),
              "lens: 24 mm shows more, 100 mm less");
        check(vp.stepView(-1) && std::abs(vp.lensLength() - 24) < 1e-9, "lens: UndoView goes back to the lens before");
        vp.setLensLength(50);
        check(std::abs(dn_viewAngle(50) - ViewportWidget::viewAngleForLens(50)) < 1e-12 &&
                  std::abs(ViewportWidget::lensForViewAngle(ViewportWidget::viewAngleForLens(35)) - 35) < 1e-9,
              "PerspectiveAngle: angle and lens go both ways");
        // DollyZoom: what is at the target keeps its size.
        vp.cameraFrame(eye, fwd, up, focal);
        const ON_3dPoint beside = target + ON_CrossProduct(fwd, up) * 10;
        const QPointF before = vp.worldToScreen(beside);
        vp.setLensLength(100, true);
        check(QLineF(vp.worldToScreen(beside), before).length() < 1e-6 && std::abs(vp.viewState().distance - 360) < 1e-6,
              "DollyZoom: twice the lens, twice as far, the target as big");
        vp.setLensLength(50, true);
        // Row 2: PlaceCameraAndTarget looks from the camera at the target.
        const ON_3dPoint camAt(100, -80, 40), look(5, 6, 7);
        check(vp.placeCamera(camAt, look), "PlaceCameraAndTarget");
        vp.cameraFrame(eye, fwd, up, focal);
        ON_3dVector want = look - camAt;
        want.Unitize();
        check(eye.DistanceTo(camAt) < 1e-6 && (fwd - want).Length() < 1e-9 && QLineF(vp.worldToScreen(look), QPointF(400, 250)).length() < 1e-6,
              "PlaceCameraAndTarget: from the camera, the target in the middle");
        // PlaceTarget: the camera stays.
        vp.placeTarget(ON_3dPoint(0, 0, 0));
        vp.cameraFrame(eye, fwd, up, focal);
        check(eye.DistanceTo(camAt) < 1e-6 && QLineF(vp.worldToScreen(ON_3dPoint::Origin), QPointF(400, 250)).length() < 1e-6,
              "PlaceTarget: the camera stays, the target in the middle");
        // Row 3: two-point perspective: a tall box's upright edges stay upright, the target in the middle.
        vp.setTwoPointPerspective(true);
        bool upright = true;
        for (double x : {-20.0, 20.0})
            for (double y : {-20.0, 20.0}) {
                const QPointF a = vp.worldToScreen(ON_3dPoint(x, y, 0)), b = vp.worldToScreen(ON_3dPoint(x, y, 60));
                upright = upright && std::abs(a.x() - b.x()) < 1e-6;
            }
        check(upright && QLineF(vp.worldToScreen(ON_3dPoint::Origin), QPointF(400, 250)).length() < 1e-6,
              "Set2-PointPerspective: upright edges upright, the target in the middle");
        // The view ray and the screen agree with the shift.
        const QPointF probe(130, 420);
        const ON_Line ray = vp.viewRay(probe);
        check(QLineF(vp.worldToScreen(ray.from + (ray.to - ray.from) * 50), probe).length() < 1e-6, "two-point: the view ray goes through the pixel");
        // Saved and put back (NamedView, the file): two-point, the lens.
        vp.setLensLength(35);
        const ON_3dmView saved = vp.namedView(QStringLiteral("2pt"));
        check(saved.m_vp.IsTwoPointPerspectiveProjection(), "two-point: saved as a two-point view");
        double lens = 0;
        saved.m_vp.GetCamera35mmLensLength(&lens);
        check(std::abs(lens - 35) < 1e-6, "named view: the lens is kept (35 mm)");
        ViewportWidget other(V::Perspective, QStringLiteral("Perspective"));
        other.resize(800, 500);
        other.applyNamedView(saved, false);
        bool same = other.twoPointPerspective() && std::abs(other.lensLength() - 35) < 1e-6;
        for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(20, -20, 60), ON_3dPoint(-30, 15, 5)})
            same = same && QLineF(other.worldToScreen(p), vp.worldToScreen(p)).length() < 1e-4;
        check(same, "two-point view put back: the same picture");
        vp.setTwoPointPerspective(false);
        // TiltView: the picture turns about its middle; a saved tilted view comes back tilted.
        const QPointF level = vp.worldToScreen(ON_3dPoint(0, 0, 30));
        vp.setRoll(30);
        const QPointF tilted = vp.worldToScreen(ON_3dPoint(0, 0, 30));
        const QPointF c(400, 250);
        check(std::abs(QLineF(c, level).length() - QLineF(c, tilted).length()) < 1e-6 && QLineF(level, tilted).length() > 1,
              "TiltView: turned about the middle");
        ViewportWidget third(V::Perspective, QStringLiteral("Perspective"));
        third.resize(800, 500);
        third.applyNamedView(vp.namedView(), false);
        check(std::abs(third.roll() - 30) < 1e-6 && QLineF(third.worldToScreen(ON_3dPoint(0, 0, 30)), tilted).length() < 1e-4,
              "TiltView: a tilted view put back is tilted the same");
        vp.setRoll(0);
        // Row 5: locked, the mouse wheel and drags do nothing.
        vp.setLocked(true);
        int refused = 0;
        QObject::connect(&vp, &ViewportWidget::lockRefused, [&](ViewportWidget*) { ++refused; });
        const auto st = vp.viewState();
        QWheelEvent wheel(QPointF(400, 250), QPointF(400, 250), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&vp, &wheel);
        vp.zoomBy(2);
        vp.setNamedView(QStringLiteral("Top"));
        check(vp.viewState().distance == st.distance && vp.view() == V::Perspective && refused >= 3, "LockViewport: the view does not move");
        check(vp.namedView().m_bLockedProjection, "LockViewport: saved with the view");
        vp.setLocked(false);
        // Row 7: WalkAbout steps along the level line of sight, the camera and target together.
        vp.placeCamera(ON_3dPoint(0, -100, 10), ON_3dPoint(0, 0, 10));
        vp.walk(5, 0, 0);
        vp.cameraFrame(eye, fwd, up, focal);
        check(eye.DistanceTo(ON_3dPoint(0, -95, 10)) < 1e-6 && vp.targetPoint().DistanceTo(ON_3dPoint(0, 5, 10)) < 1e-6, "WalkAbout: forward");
        vp.walk(0, 3, 0);
        vp.cameraFrame(eye, fwd, up, focal);
        check(eye.DistanceTo(ON_3dPoint(3, -95, 10)) < 1e-6, "WalkAbout: to the right");
        vp.lookAround(90, 0);
        vp.cameraFrame(eye, fwd, up, focal);
        check(eye.DistanceTo(ON_3dPoint(3, -95, 10)) < 1e-6 && (fwd - ON_3dVector(-1, 0, 0)).Length() < 1e-9, "WalkAbout: turning the head, the camera stays");
        // Linked parallel views: the same scale and middle.
        ViewportWidget top(V::Top, QStringLiteral("Top")), front(V::Front, QStringLiteral("Front"));
        top.resize(600, 400);
        front.resize(600, 400);
        top.zoomBy(3);
        top.setParallelFrame(top.pixelsPerUnit(), ON_3dPoint(12, 7, 0));
        front.setParallelFrame(top.pixelsPerUnit(), top.viewCentre());
        check(std::abs(front.pixelsPerUnit() - top.pixelsPerUnit()) < 1e-12 && std::abs(front.viewCentre().x - 12) < 1e-9,
              "SynchronizeViews: the same scale and middle");
    }
    {
        // docs/commands/layouts_details.md, rows 2 and 3 (the viewport's side): a detail's viewport shows the model at the
        // detail's scale over the page; worked in, it pans and zooms; locked, it does neither.
        auto check = [&](bool ok, const char* what) {
            ++checks;
            if (!ok) {
                ++failed;
                std::printf("  FAIL %s\n", what);
            }
        };
        dn::Document doc;
        doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1000, 500, 0)));
        dn::Page page;
        page.id = ON_CreateId();
        page.name = "Sheet";
        page.width = 420, page.height = 297;
        doc.setPages({page});
        const ON_DetailView d = dn::makeDetail(ON_2dPoint(10, 10), ON_2dPoint(110, 85), "Top", dn::modelFrame(doc), doc.units(), 50);
        const dn::ObjectId id = doc.add(d);
        doc.setObjectSpace(id, page.id);
        doc.setCurrentPage(page.id);
        doc.setActiveDetail(id);
        const double k = 4;  // the page at 4 pixels to the paper millimetre
        ViewportWidget det(V::Top, QStringLiteral("Detail"));
        det.setDocument(&doc);
        det.setLayoutRole(2, page.id, id);
        det.resize(int(100 * k), int(75 * k));
        det.applyNamedView(d.m_view, false);
        det.setParallelFrame(k * d.m_page_per_model_ratio, dn::detailCentre(d));
        check(std::abs(det.pixelsPerUnit() - k / 50) < 1e-12, "Detail 1:50: one paper mm (4 px) shows 50 model mm");
        check(det.viewCentre().DistanceTo(dn::detailCentre(d)) < 1e-6, "Detail: the model's middle in the middle");
        // Worked in: the middle button pans, the wheel zooms.
        const ON_3dPoint before = det.viewCentre();
        auto drag = [&](Qt::MouseButton b, QPointF from, QPointF to) {
            QMouseEvent press(QEvent::MouseButtonPress, from, det.mapToGlobal(from), b, b, Qt::NoModifier);
            QMouseEvent move(QEvent::MouseMove, to, det.mapToGlobal(to), Qt::NoButton, b, Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease, to, det.mapToGlobal(to), b, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(&det, &press);
            QCoreApplication::sendEvent(&det, &move);
            QCoreApplication::sendEvent(&det, &release);
        };
        drag(Qt::MiddleButton, QPointF(200, 150), QPointF(240, 150));
        check(std::abs(det.viewCentre().x - (before.x - 40 / (k / 50))) < 1e-6, "Detail worked in: panned");
        const double ppu = det.pixelsPerUnit();
        QWheelEvent wheel(QPointF(200, 150), QPointF(200, 150), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&det, &wheel);
        check(std::abs(det.pixelsPerUnit() - ppu) > 1e-9, "Detail worked in: zoomed");
        // Locked: neither.
        det.setLocked(true);
        const double locked = det.pixelsPerUnit();
        const ON_3dPoint at = det.viewCentre();
        QCoreApplication::sendEvent(&det, &wheel);
        drag(Qt::MiddleButton, QPointF(200, 150), QPointF(260, 180));
        check(std::abs(det.pixelsPerUnit() - locked) < 1e-12 && det.viewCentre().DistanceTo(at) < 1e-9, "Detail locked: no zoom, no pan");
        // The page itself stays flat: it cannot be turned.
        ViewportWidget pg(V::Top, QStringLiteral("Page"));
        pg.setDocument(&doc);
        pg.setLayoutRole(1, page.id, 0, page.width, page.height);
        pg.resize(600, 420);
        const ON_Plane flat = pg.viewPlane();
        pg.rotateCamera(30, 20);
        check((pg.viewPlane().zaxis - flat.zaxis).Length() < 1e-12, "Page: not turned");
    }
    {
        // Grid and grid snap (docs/commands/grid_snap.md, rows 1 and 3): each viewport its own grid, kept in its 3dm view.
        ViewportWidget a(V::Top, QStringLiteral("Top")), b(V::Front, QStringLiteral("Front"));
        check(a.grid() == dn::GridSettings{}, "Grid: the standard one at first");
        dn::GridSettings g;
        g.spacing = 5, g.majorEvery = 4, g.extents = 100, g.snapSpacing = 2;
        a.setGrid(g);
        check(a.grid() == g && b.grid() == dn::GridSettings{}, "Grid: set on one viewport only");
        const ON_3dmView v = a.namedView();
        check(v.m_cplane.m_grid_spacing == 5 && v.m_cplane.m_grid_thick_frequency == 4 && v.m_cplane.m_grid_line_count == 20 &&
                  v.m_cplane.m_snap_spacing == 2,
              "Grid: in the view's construction plane");
        check(dn::gridFromView(v) == g, "Grid: read back from the view");
        dn::GridSettings bad;
        bad.spacing = -3, bad.majorEvery = 0;
        a.setGrid(bad);
        check(a.grid().spacing == 1 && a.grid().majorEvery == 1, "Grid: wrong values made sensible");
    }
    {
        // Row 5: pictures drawn by the child process (see captureChecks).
        QProcess child;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.remove(QStringLiteral("QT_QPA_PLATFORM"));
        env.insert(QStringLiteral("QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM"), QStringLiteral("1"));  // no Dock icon
        child.setProcessEnvironment(env);
        child.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--capture")});
        const bool finished = child.waitForFinished(120000);
        std::printf("%s", child.readAllStandardOutput().constData());
        check(finished && child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0, "view capture checks");
    }
    std::printf("%s viewport_mapping (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
    return failed ? 1 : 0;
}
