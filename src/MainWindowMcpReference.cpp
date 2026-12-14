// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cards 35L-0 / 35L-A (docs/commands/ai_modeling_logic.md): the window's side of MCP's view_proportions (control
// channel cmd "proportions", read only) and reference_image (cmd "reference": place / remove the view's background
// bitmap, Modeling permission; cmd "overlay": a screenshot with the image over it or beside it, read only). The tools
// are in McpModelingLogic.cpp; the measuring in core/ViewProportions.h. Answers are English, for the AI client.
// Card 39B1: reference_image op=measure (image pixels to model lengths) and op=guess (hidden sizes) come in as
// "proportions" with action measure / guess; view_proportions sections= (widths at heights, image against model); the
// overlay draws the model's lines in a colour of their own, a region larger, and side_by_side asked by mode= too.
#include "MainWindow.h"

#include <map>
#include <variant>

#include <QBuffer>
#include <QCoreApplication>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPainter>

#include "ViewportWidget.h"
#include "core/Framing.h"
#include "core/ImageMeasure.h"
#include "core/ImageSilhouette.h"
#include "core/ObjectInfo.h"
#include "core/ViewImages.h"
#include "core/ViewProportions.h"

namespace {

QJsonObject refFail(const QString& why) { return {{"ok", false}, {"error", why}}; }

QJsonObject partJson(const dn::ProjectedPart& p, const dn::ProjectedPart& whole)
{
    const double h = std::max(whole.height(), 1e-9), w = std::max(whole.width(), 1e-9);
    QJsonArray ids;
    for (dn::ObjectId id : p.ids) ids.append(qint64(id));
    QJsonObject o{{"label", QString::fromStdString(p.label)}, {"ids", ids}, {"shown", p.shown}};
    if (!p.shown) return o;
    o["box_px"] = QJsonArray{p.left, p.top, p.right, p.bottom};
    o["w"] = p.width() / h;
    o["h"] = p.height() / h;
    o["aspect"] = p.width() / std::max(p.height(), 1e-9);
    o["x"] = QJsonArray{(p.left - whole.left) / w, (p.right - whole.left) / w};
    o["y"] = QJsonArray{(p.top - whole.top) / h, (p.bottom - whole.top) / h};
    o["area"] = whole.area > 0 ? p.area / whole.area : 0.0;
    return o;
}


// ---- Card 39B1: measuring on the reference image.
dn::RgbImage rgbOf(const QImage& q0)
{
    const QImage q = q0.convertToFormat(QImage::Format_RGB32);
    dn::RgbImage r;
    r.width = q.width(), r.height = q.height();
    r.pixels.resize(size_t(r.width) * size_t(r.height));
    for (int y = 0; y < r.height; ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(q.constScanLine(y));
        for (int x = 0; x < r.width; ++x) r.pixels[size_t(y) * size_t(r.width) + size_t(x)] = line[x] & 0xffffff;
    }
    return r;
}

QString unitsName(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Millimeters: return QStringLiteral("mm");
    case ON::LengthUnitSystem::Centimeters: return QStringLiteral("cm");
    case ON::LengthUnitSystem::Meters: return QStringLiteral("m");
    case ON::LengthUnitSystem::Inches: return QStringLiteral("in");
    case ON::LengthUnitSystem::Feet: return QStringLiteral("ft");
    default: return QStringLiteral("units");
    }
}

QString n0(double v)  // a length as told: whole numbers when large, three significant figures when small
{
    if (std::fabs(v) >= 100) return QString::number(v, 'f', 0);
    if (std::fabs(v) >= 1) return QString::number(v, 'f', 1);
    return QString::number(v, 'g', 3);
}

// "z=40000", "x = 0", "y=-500": the plane where that coordinate is the value.
std::optional<ON_Plane> axisPlane(const QString& text)
{
    QString t = text;
    t.remove(QLatin1Char(' '));
    if (t.size() < 3 || t.at(1) != QLatin1Char('=')) return std::nullopt;
    bool ok = false;
    const double v = t.mid(2).toDouble(&ok);
    if (!ok) return std::nullopt;
    const QChar a = t.at(0).toLower();
    if (a == u'z') return ON_Plane(ON_3dPoint(0, 0, v), ON_3dVector(0, 0, 1));
    if (a == u'x') return ON_Plane(ON_3dPoint(v, 0, 0), ON_3dVector(1, 0, 0));
    if (a == u'y') return ON_Plane(ON_3dPoint(0, v, 0), ON_3dVector(0, 1, 0));
    return std::nullopt;
}

std::optional<ON_3dPoint> hit(const ON_Line& ray, const ON_Plane& plane)
{
    double t = 0;
    if (!ON_Intersect(ray, plane, &t)) return std::nullopt;
    const ON_3dPoint p = ray.PointAt(t);
    if (!p.IsValid()) return std::nullopt;
    return p;
}

std::optional<ON_2dPoint> pointOf(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (a.size() != 2 || !a.at(0).isDouble() || !a.at(1).isDouble()) return std::nullopt;
    return ON_2dPoint(a.at(0).toDouble(), a.at(1).toDouble());
}

std::optional<dn::PixelBox> boxOf(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    std::vector<ON_2dPoint> pts;
    if (a.size() == 4 && a.at(0).isDouble()) {
        pts = {ON_2dPoint(a.at(0).toDouble(), a.at(1).toDouble()), ON_2dPoint(a.at(2).toDouble(), a.at(3).toDouble())};
    } else {
        for (const auto& p : a)
            if (auto q = pointOf(p)) pts.push_back(*q);
    }
    if (pts.size() < 2) return std::nullopt;
    dn::PixelBox b{pts[0].x, pts[0].y, pts[0].x, pts[0].y};
    for (const auto& p : pts) b.left = std::min(b.left, p.x), b.right = std::max(b.right, p.x), b.top = std::min(b.top, p.y), b.bottom = std::max(b.bottom, p.y);
    return b;
}

// The reference image: from path, else the view's background image; its pixels when it can be read, else its size
// from image_size (enough to place points, not to read the silhouette).
struct RefImage {
    QString path;
    QImage image;
    double width = 0, height = 0;
};
std::optional<RefImage> refImageOf(const QJsonObject& req, ViewportWidget* vp, QString* why)
{
    RefImage r;
    r.path = req.value(QStringLiteral("path")).toString().trimmed();
    if (r.path.isEmpty() && vp->viewBitmap()) r.path = QString::fromStdString(vp->viewBitmap()->path);
    if (!r.path.isEmpty()) {
        r.image = QImage(r.path);
        if (r.image.isNull()) {
            *why = QStringLiteral("%1 cannot be read as an image.").arg(r.path);
            return std::nullopt;
        }
        r.image.setDevicePixelRatio(1.0);
        r.width = r.image.width(), r.height = r.image.height();
        return r;
    }
    const QJsonArray size = req.value(QStringLiteral("image_size")).toArray();
    if (size.size() == 2 && size.at(0).toDouble() > 0 && size.at(1).toDouble() > 0) {
        r.width = size.at(0).toDouble(), r.height = size.at(1).toDouble();
        return r;
    }
    *why = QStringLiteral("Give path (the reference image), or place it in %1 first (reference_image op=place), or image_size=[w, h] (its pixels).").arg(vp->title());
    return std::nullopt;
}

// Model units per view pixel at a point, across the view in direction `n` (view pixels): two rays hitting the plane
// through the point that faces the camera.
double unitsPerViewPixel(ViewportWidget* vp, const ON_3dPoint& at, const ON_2dPoint& p, const ON_2dVector& n)
{
    const ON_Line r0 = vp->viewRay(QPointF(p.x, p.y)), r1 = vp->viewRay(QPointF(p.x + n.x, p.y + n.y));
    ON_3dVector dir = r0.Direction();
    if (!dir.Unitize()) return 0;
    const ON_Plane facing(at, dir);
    const auto a = hit(r0, facing), b = hit(r1, facing);
    return a && b ? a->DistanceTo(*b) : 0;
}

// Where a point of the image lands in the model.
struct Where {
    ON_Plane plane;
    QString said;
    bool facing = false;  // card 39G2: a plane facing the camera (at, or the view's target): lengths across the view
};
// A plane named (z=0 ...), or through a point facing the camera (at), or the fallback, else through the view's target
// facing the camera.
std::variant<Where, QString> whereOf(ViewportWidget* vp, const QJsonObject& o, const std::optional<Where>& fallback)
{
    if (o.contains(QStringLiteral("plane"))) {
        const auto pl = axisPlane(o.value(QStringLiteral("plane")).toString());
        if (!pl) return QStringLiteral("plane is \"z=<height>\", \"x=<value>\" or \"y=<value>\" (not %1).").arg(o.value(QStringLiteral("plane")).toString());
        QString name = o.value(QStringLiteral("plane")).toString();
        name.remove(QLatin1Char(' '));
        return Where{*pl, QStringLiteral("on the plane %1").arg(name)};
    }
    if (o.contains(QStringLiteral("at"))) {
        const QJsonArray a = o.value(QStringLiteral("at")).toArray();
        if (a.size() != 3) return QStringLiteral("at is a point [x, y, z] of the model (the measured thing's depth).");
        const ON_3dPoint p(a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble());
        ON_3dVector d = vp->viewRay(vp->worldToScreen(p)).Direction();
        d.Unitize();
        return Where{ON_Plane(p, d), QStringLiteral("at the depth of [%1, %2, %3], facing the camera").arg(n0(p.x), n0(p.y), n0(p.z)), true};
    }
    if (fallback) return *fallback;
    const ON_3dPoint t = vp->targetPoint();
    ON_3dVector d = vp->viewRay(QPointF(vp->width() / 2.0, vp->height() / 2.0)).Direction();
    d.Unitize();
    return Where{ON_Plane(t, d), QStringLiteral("at the depth of the view's target [%1, %2, %3], facing the camera").arg(n0(t.x), n0(t.y), n0(t.z)), true};
}

std::optional<ON_3dVector> directionOf(const QJsonValue& v);  // card 39F, below
QString p3(const ON_3dPoint& p);                             // card 39F, below

// ---- Card 39G2: a length along a known direction (a plate's thickness, a height). On a plane facing the camera a
// segment measures its length across the view: an edge at a slant to the image comes out shortened by the slant's
// cosine (a 6 mm plate's edge seen from 45 degrees above read 4.2). With along= the first end lands on the plane as
// before and the second is the point along that direction its ray passes closest to (core/ImageMeasureAlong.cpp).
struct AlongMeasure {
    ON_3dPoint to;
    double length = 0;  // signed, along the direction, the known length's factor applied
    double offDeg = 0;  // how far the segment on the image turns from the direction's drawing there
    double missPx = 0;  // how far the second end's ray passes from the line, in view pixels
    QString name;
};
QString directionName(const ON_3dVector& d)
{
    for (int i = 0; i < 3; ++i)
        if (std::fabs(std::fabs(d[i]) - 1) < 1e-9) return QString(QLatin1Char("xyz"[i]));
    return QStringLiteral("[%1, %2, %3]").arg(d.x, 0, 'g', 3).arg(d.y, 0, 'g', 3).arg(d.z, 0, 'g', 3);
}
std::optional<AlongMeasure> measureAlong(ViewportWidget* vp, const dn::ImageFit& fit, const ON_2dPoint& ia, const ON_2dPoint& ib,
                                         const ON_3dPoint& A, const ON_3dVector& d, double factor)
{
    const ON_2dPoint va = fit.toView(ia), vb = fit.toView(ib);
    const auto r = dn::lengthAlong(A, d, vp->viewRay(QPointF(vb.x, vb.y)));
    if (!r) return std::nullopt;
    const ON_3dPoint B = A + r->along * d;
    const QPointF pa = vp->worldToScreen(A), pb = vp->worldToScreen(B);
    AlongMeasure m;
    m.to = A + factor * r->along * d;
    m.length = factor * r->along;
    m.missPx = std::hypot(pb.x() - vb.x, pb.y() - vb.y);
    // The direction drawn at A (a short step along it), against the segment on the image.
    const double step = std::max(std::fabs(r->along), 1e-6 * std::max(1.0, A.DistanceTo(ON_3dPoint::Origin)));
    const QPointF pd = vp->worldToScreen(A + step * d);
    m.offDeg = dn::imageAngleDeg(ON_2dVector(vb.x - va.x, vb.y - va.y), ON_2dVector(pd.x() - pa.x(), pd.y() - pa.y()));
    m.name = directionName(d);
    return m;
}
// On a plane facing the camera: when the segment on the image runs the way an axis is drawn there (within 6 deg) and
// its length along that axis differs from the length across the view by more than 3%, a line saying both.
QString alongHint(ViewportWidget* vp, const dn::ImageFit& fit, const ON_2dPoint& ia, const ON_2dPoint& ib, const ON_3dPoint& A, double across, double factor)
{
    const ON_2dPoint va = fit.toView(ia), vb = fit.toView(ib);
    if (va.DistanceTo(vb) < 3) return {};
    std::optional<AlongMeasure> best;
    for (const ON_3dVector& d : {ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1)}) {
        const auto m = measureAlong(vp, fit, ia, ib, A, d, factor);
        if (m && m->offDeg <= 6 && (!best || m->offDeg < best->offDeg)) best = m;
    }
    if (!best || std::fabs(std::fabs(best->length) - across) <= 0.03 * across) return {};
    return QStringLiteral("  if it runs along %1 in the model (a thickness, a height, an edge that way), it is %2: give along=\"%1\". On a plane facing "
                          "the camera a length at a slant to the image is shortened (here x%3).")
        .arg(best->name, n0(std::fabs(best->length)))
        .arg(across / std::max(std::fabs(best->length), 1e-12), 0, 'f', 2);
}

// ---- Card 39G2: the overlay's model layer (drawn alone in Technical) recoloured: dark pixels are lines in `colour`,
// light ones the faces, a faint tint; pixels marked pure blue (the smooth joins, when asked) in `seams`. Answers how
// many pixels are seams.
qint64 recolourModelLines(QImage& model, const QColor& colour, const std::optional<QColor>& seams)
{
    qint64 seamPixels = 0;
    for (int y = 0; y < model.height(); ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(model.scanLine(y));
        for (int x = 0; x < model.width(); ++x) {
            const int a = qAlpha(row[x]);
            if (!a) continue;
            const int blue = qBlue(row[x]) - std::max(qRed(row[x]), qGreen(row[x]));  // the seams' mark over white faces
            if (seams && blue > 40) {
                row[x] = qRgba(seams->red(), seams->green(), seams->blue(), int(std::lround(a * std::min(1.0, blue / 200.0))));
                ++seamPixels;
                continue;
            }
            const double lum = 0.3 * qRed(row[x]) + 0.59 * qGreen(row[x]) + 0.11 * qBlue(row[x]);
            const double line = std::clamp((200.0 - lum) / 120.0, 0.0, 1.0);  // dark: a line; light: the faces
            row[x] = qRgba(colour.red(), colour.green(), colour.blue(), int(std::lround(a * std::max(line, 0.12))));
        }
    }
    return seamPixels;
}
QString overlaySeamsNote(bool seams, qint64 seamPixels, const QColor& seamColour)
{
    if (!seams) return QStringLiteral(" Seams where faces join smoothly left out (seams=false).");
    if (!seamPixels) return QStringLiteral(" No seams where faces join smoothly show (no fillets or blends in view).");
    return QStringLiteral(" The seams where faces join smoothly (a fillet's or a blend's edges with its neighbours) in %1, thinner: compare them "
                          "with the image's lines to check a radius (seams=false leaves them out).")
        .arg(seamColour.name());
}

// reference_image op=measure: lengths between points of the image, in model units.
QJsonObject measureOnImage(const dn::Document& doc, ViewportWidget* vp, const QJsonObject& req)
{
    QString why;
    const auto ref = refImageOf(req, vp, &why);
    if (!ref) return refFail(why);
    const dn::ImageFit fit = dn::ImageFit::of(ref->width, ref->height, vp->width(), vp->height());
    const QString u = unitsName(doc.units());
    const bool parallel = vp->view() != ViewportWidget::View::Perspective;
    std::optional<Where> common;
    if (req.contains(QStringLiteral("plane")) || req.contains(QStringLiteral("at"))) {
        auto w = whereOf(vp, req, std::nullopt);
        if (auto* e = std::get_if<QString>(&w)) return refFail(*e);
        common = std::get<Where>(w);
    }
    auto onModel = [&](const ON_2dPoint& img, const ON_Plane& plane) -> std::optional<ON_3dPoint> {
        const ON_2dPoint v = fit.toView(img);
        return hit(vp->viewRay(QPointF(v.x, v.y)), plane);
    };

    // The segments: points=[[x1, y1], [x2, y2]] (one), or segments=[{label, points, plane | at}].
    struct Seg {
        QString label;
        ON_2dPoint a, b;
        QJsonObject spec;
    };
    std::vector<Seg> segs;
    auto readSeg = [&](const QJsonObject& o, const QString& label) -> std::optional<QString> {
        const QJsonArray pts = o.value(QStringLiteral("points")).toArray();
        const auto a = pts.size() == 2 ? pointOf(pts.at(0)) : std::nullopt;
        const auto b = pts.size() == 2 ? pointOf(pts.at(1)) : std::nullopt;
        if (!a || !b) return QStringLiteral("%1: points is [[x1, y1], [x2, y2]], pixels of the image from its top left.").arg(label);
        segs.push_back({o.value(QStringLiteral("label")).toString(label), *a, *b, o});
        return std::nullopt;
    };
    if (req.contains(QStringLiteral("points"))) {
        QJsonObject one{{"points", req.value(QStringLiteral("points"))}};
        if (auto bad = readSeg(one, QStringLiteral("points"))) return refFail(*bad);
    }
    const QJsonArray segList = req.value(QStringLiteral("segments")).toArray();
    for (qsizetype i = 0; i < segList.size(); ++i)
        if (auto bad = readSeg(segList.at(i).toObject(), QStringLiteral("segment %1").arg(i + 1))) return refFail(*bad);
    const bool silhouette = req.value(QStringLiteral("silhouette")).toBool();
    if (segs.empty() && !silhouette)
        return refFail(QStringLiteral("op=measure needs points=[[x1, y1], [x2, y2]] (pixels of the image), segments=[{\"label\": ..., \"points\": [...], "
                                      "\"plane\": \"z=0\"}, ...], or silhouette=true (the box round what differs from the image's background)."));

    // A known length: model units per image pixel straight (by pixels), and the camera's scale checked against it.
    std::optional<double> upp;
    std::optional<double> knownLen;
    std::optional<Seg> knownSeg;
    if (req.contains(QStringLiteral("known"))) {
        const QJsonObject k = req.value(QStringLiteral("known")).toObject();
        const QJsonArray pts = k.value(QStringLiteral("points")).toArray();
        const auto a = pts.size() == 2 ? pointOf(pts.at(0)) : std::nullopt;
        const auto b = pts.size() == 2 ? pointOf(pts.at(1)) : std::nullopt;
        const double L = k.value(QStringLiteral("length")).toDouble();
        if (!a || !b || !(L > 0))
            return refFail(QStringLiteral("known is {\"points\": [[x1, y1], [x2, y2]], \"length\": L}: two points of the image and the model length between them."));
        upp = dn::unitsPerPixel(*a, *b, L);
        if (!upp) return refFail(QStringLiteral("known: its two points are the same pixel."));
        knownLen = L;
        knownSeg = Seg{QStringLiteral("known"), *a, *b, k};
    }
    // Card 39H1: snap=true (or a radius in image pixels, default 6): each end moved to the nearest edge along its
    // segment, found on the image sampled every quarter pixel (a local zoom): a drawn line's middle (its width taken
    // off, as the true edge is), else the strongest step. Each length gets an estimated error from how sure its ends are.
    struct EndSnap {
        double moved = 0, line = 0, err = 1.0;  // err: +- image pixels (1: a point picked by hand)
        bool found = false, isLine = false;
        int rejected = 0;  // card 39J1: edges near it not taken (not crossing the segment)
        QString why;       // card 39J1: why it was kept
    };
    std::vector<std::pair<EndSnap, EndSnap>> segSnaps(segs.size());
    std::pair<EndSnap, EndSnap> knownSnap;
    const QJsonValue snapV = req.value(QStringLiteral("snap"));
    const double snapRadius = snapV.isDouble() ? snapV.toDouble() : snapV.toBool() ? 6.0 : 0.0;
    std::optional<dn::RgbImage> snapImg;
    if (snapRadius > 0) {
        if (ref->image.isNull()) return refFail(QStringLiteral("snap reads the image's pixels: give path= (or place the image in the view)."));
        snapImg = rgbOf(ref->image);
    }
    // Card 39J1: each end only to an edge crossing the segment, on its line, no further in than 45% of the way to the
    // other end (a thin tube's near side never takes its far side's line, nor a seam running along it); none: kept, said.
    auto snapSeg = [&](Seg& s, std::pair<EndSnap, EndSnap>& r) {
        ON_2dVector d(s.b.x - s.a.x, s.b.y - s.a.y);
        if (!snapImg || !d.Unitize()) return;
        const ON_2dPoint a0 = s.a, b0 = s.b;  // both ends as given: each looks toward the other's
        auto one = [&](ON_2dPoint& p, EndSnap& e, const ON_2dVector& in) {
            const dn::SnapAcross a = dn::snapEdgeAcross(*snapImg, p, &p == &s.a ? b0 : a0, snapRadius);
            e.rejected = a.rejected;
            if (const auto& edge = a.edge) {
                p = ON_2dPoint(p.x + edge->at * in.x, p.y + edge->at * in.y);
                e.found = true, e.moved = edge->at, e.isLine = edge->line, e.line = edge->lineWidth;
                e.err = edge->line ? std::max(0.25, 0.2 * edge->lineWidth) : 0.5;
            } else {
                e.why = QString::fromStdString(a.why);
            }
        };
        one(s.a, r.first, d), one(s.b, r.second, ON_2dVector(-d.x, -d.y));
    };
    for (size_t i = 0; i < segs.size(); ++i) snapSeg(segs[i], segSnaps[i]);
    double knownRel = 0;  // the known length's share of the error (its ends as sure as they are)
    if (knownSeg) {
        snapSeg(*knownSeg, knownSnap);
        if (snapImg) upp = dn::unitsPerPixel(knownSeg->a, knownSeg->b, *knownLen);
        if (!upp) return refFail(QStringLiteral("known: its two points snapped to the same edge: give them farther apart, or snap=false."));
        knownRel = std::hypot(knownSnap.first.err, knownSnap.second.err) / std::max(1e-9, knownSeg->a.DistanceTo(knownSeg->b));
    }
    auto errNote = [&](size_t i, double L, QJsonObject& o) {
        const Seg& s = segs[i];
        const auto& sn = segSnaps[i];
        const double px = s.a.DistanceTo(s.b), errPx = std::hypot(sn.first.err, sn.second.err);
        const double errL = std::hypot(errPx * L / std::max(px, 1e-9), knownRel * L);
        o["err"] = errL;
        o["err_px"] = errPx;
        QString t = QStringLiteral("  +- %1 (+- %2 px%3)").arg(n0(errL)).arg(errPx, 0, 'f', 1)
                        .arg(knownRel > 0 ? QStringLiteral(", and the known length's %1%").arg(knownRel * 100, 0, 'f', 1) : QString());
        if (snapImg) {
            QStringList ends;
            for (const EndSnap* e : {&sn.first, &sn.second})
                ends << (!e->found ? QStringLiteral("not moved (%1)").arg(e->why.isEmpty() ? QStringLiteral("no edge within %1 px").arg(snapRadius, 0, 'f', 0) : e->why)
                         : (e->isLine ? QStringLiteral("moved %1 px to the middle of a line %2 px wide").arg(e->moved, 0, 'f', 1).arg(e->line, 0, 'f', 1)
                                      : QStringLiteral("moved %1 px to a step").arg(e->moved, 0, 'f', 1)) +
                               (e->rejected ? QStringLiteral(", %1 nearer mark%2 not crossing the segment passed over").arg(e->rejected).arg(e->rejected == 1 ? QString() : QStringLiteral("s")) : QString()));
            t += QStringLiteral("; snapped (only to edges crossing the segment, on its line; the image sampled every quarter pixel near each end): first end %1, second %2").arg(ends.at(0), ends.at(1));
            o["snapped"] = QJsonArray{QJsonArray{s.a.x, s.a.y}, QJsonArray{s.b.x, s.b.y}};
            o["snap_found"] = QJsonArray{sn.first.found, sn.second.found};
            if (!sn.first.found || !sn.second.found) o["snap_kept"] = QJsonArray{sn.first.why, sn.second.why};
        } else {
            t += QStringLiteral(" for ends picked by hand: snap=true moves them to the nearest edge, the drawn line's width taken off");
        }
        return t;
    };
    // By the camera: a segment with plane or at, or one for all, or no known length.
    auto byCamera = [&](const Seg& s) {
        return s.spec.contains(QStringLiteral("plane")) || s.spec.contains(QStringLiteral("at")) || common.has_value() || !upp;
    };
    QStringList lines;
    QJsonArray out;
    lines << QStringLiteral("%1 (%2 x %3 px) fitted into %4 (%5 x %6 px): 1 image px = %7 view px. Lengths in %8.")
                 .arg(ref->path.isEmpty() ? QStringLiteral("the image") : QFileInfo(ref->path).fileName())
                 .arg(ref->width, 0, 'f', 0)
                 .arg(ref->height, 0, 'f', 0)
                 .arg(vp->title())
                 .arg(vp->width())
                 .arg(vp->height())
                 .arg(fit.scale, 0, 'f', 3)
                 .arg(u);
    double factor = 1;
    bool anyCamera = silhouette;
    for (const Seg& s : segs) anyCamera = anyCamera || byCamera(s);
    if (knownSeg && anyCamera) {
        auto w = whereOf(vp, knownSeg->spec, common);
        if (auto* e = std::get_if<QString>(&w)) return refFail(QStringLiteral("known: ") + *e);
        const Where where = std::get<Where>(w);
        const auto a = onModel(knownSeg->a, where.plane), b = onModel(knownSeg->b, where.plane);
        if (a && b && a->DistanceTo(*b) > 0) {
            factor = *knownLen / a->DistanceTo(*b);
            lines << QStringLiteral("known: %1 with this camera %2; you say %3, so the camera's scale is off by x%4: the lengths by the camera below "
                                    "are multiplied by it (or move the camera: its distance x%5).")
                         .arg(n0(a->DistanceTo(*b)), where.said, n0(*knownLen))
                         .arg(factor, 0, 'f', 3)
                         .arg(1 / factor, 0, 'f', 3);
        }
    }
    for (size_t si = 0; si < segs.size(); ++si) {
        const Seg& s = segs[si];
        const double px = s.a.DistanceTo(s.b);
        QJsonObject o{{"label", s.label}, {"pixels", px}};
        if (!byCamera(s)) {
            const double L = px * *upp;
            o["length"] = L;
            o["how"] = QStringLiteral("known");
            lines << QStringLiteral("- %1: %2 px -> %3 (by the known length, %4 a pixel: right at the known length's depth, or in a parallel view)")
                         .arg(s.label)
                         .arg(px, 0, 'f', 1)
                         .arg(n0(L))
                         .arg(*upp, 0, 'g', 4);
            lines << errNote(si, L, o);
            out.append(o);
            continue;
        }
        auto w = whereOf(vp, s.spec, common);
        if (auto* e = std::get_if<QString>(&w)) return refFail(s.label + QStringLiteral(": ") + *e);
        const Where where = std::get<Where>(w);
        const auto a = onModel(s.a, where.plane), b = onModel(s.b, where.plane);
        if (!a || !b) {
            lines << QStringLiteral("- %1: the view's rays through these points do not reach that plane (edge on, or behind the camera).").arg(s.label);
            o["error"] = QStringLiteral("no hit");
            out.append(o);
            continue;
        }
        const ON_3dPoint A = *a, B = A + factor * (*b - A);
        const double L = A.DistanceTo(B);
        // Card 39G2: along= (the segment's, else the one for all): the length along that direction.
        const QJsonValue alongV = s.spec.contains(QStringLiteral("along")) ? s.spec.value(QStringLiteral("along")) : req.value(QStringLiteral("along"));
        if (!alongV.isUndefined()) {
            const auto d = directionOf(alongV);
            if (!d) return refFail(s.label + QStringLiteral(": along is \"x\", \"y\", \"z\" or [dx, dy, dz]: the direction the measured length runs in the model (a plate's thickness: its normal; a height: z)."));
            const auto m = measureAlong(vp, fit, s.a, s.b, A, *d, factor);
            if (!m) {
                lines << QStringLiteral("- %1: the camera looks straight along %2: a length that way cannot be read in this view.").arg(s.label, directionName(*d));
                o["error"] = QStringLiteral("along the line of sight");
                out.append(o);
                continue;
            }
            o["length"] = std::fabs(m->length);
            o["how"] = QStringLiteral("camera, along %1").arg(m->name);
            o["across_view"] = L;
            o["off_deg"] = m->offDeg;
            o["from"] = QJsonArray{A.x, A.y, A.z};
            o["to"] = QJsonArray{m->to.x, m->to.y, m->to.z};
            lines << QStringLiteral("- %1: %2 px -> %3 along %4 (its first end %5): from %6 to %7 (across the view it would read %8)")
                         .arg(s.label)
                         .arg(px, 0, 'f', 1)
                         .arg(n0(std::fabs(m->length)), m->name, where.said, p3(A), p3(m->to), n0(L));
            if (m->offDeg > 8)
                lines << QStringLiteral("  (on the image this segment turns %1 deg from the way %2 runs there, and its second end is %3 view px off that line: "
                                        "is it really along %2? Check the points and the camera.)")
                             .arg(m->offDeg, 0, 'f', 0).arg(m->name).arg(m->missPx, 0, 'f', 1);
            lines << errNote(si, std::fabs(m->length), o);
            out.append(o);
            continue;
        }
        o["length"] = L;
        o["how"] = QStringLiteral("camera");
        o["from"] = QJsonArray{A.x, A.y, A.z};
        o["to"] = QJsonArray{B.x, B.y, B.z};
        lines << QStringLiteral("- %1: %2 px -> %3 %4: from [%5, %6, %7] to [%8, %9, %10] (dx %11, dy %12, dz %13)")
                     .arg(s.label)
                     .arg(px, 0, 'f', 1)
                     .arg(n0(L), where.said)
                     .arg(n0(A.x), n0(A.y), n0(A.z), n0(B.x), n0(B.y), n0(B.z))
                     .arg(n0(B.x - A.x), n0(B.y - A.y), n0(B.z - A.z));
        lines << errNote(si, L, o);
        if (where.facing) {
            const QString hint = alongHint(vp, fit, s.a, s.b, A, L, factor);
            if (!hint.isEmpty()) {
                lines << hint;
                o["hint"] = hint.trimmed();
            }
        }
        out.append(o);
    }
    QJsonObject numbers{{"segments", out}, {"fit", QJsonArray{fit.x0, fit.y0, fit.scale}}};
    if (silhouette) {
        if (ref->image.isNull()) return refFail(QStringLiteral("silhouette=true reads the image's pixels: give path (or place the image in the view)."));
        const dn::RgbImage img = rgbOf(ref->image);
        const dn::ImageBackground bg = dn::imageBackground(img);
        const auto clip = req.contains(QStringLiteral("box")) ? boxOf(req.value(QStringLiteral("box"))) : std::nullopt;
        // Card 39G1: every backdrop colour (the grid's floor too), thin lines touching the object (the world axes, grid
        // lines) left out, its seams filled.
        const dn::ObjectMask object = dn::objectMask(img, clip);
        const auto box = object.empty() ? std::nullopt : std::optional<dn::PixelBox>(object.box);
        const QString bgName = QStringLiteral("#%1").arg(bg.colour, 6, 16, QLatin1Char('0'));
        if (!box) {
            lines << QStringLiteral("silhouette: nothing differs from the background (%1)%2.").arg(bgName, clip ? QStringLiteral(" inside box") : QString());
        } else {
            lines << QStringLiteral("silhouette: what differs from the background (%1, %2% of the border) %3: [%4, %5] to [%6, %7] px, %8 x %9 px")
                         .arg(bgName)
                         .arg(int(std::lround(bg.share * 100)))
                         .arg(clip ? QStringLiteral("inside box, its largest piece")
                                   : QStringLiteral("in the whole image, its largest piece (thin lines touching it, under 5 px across: axes, grid lines, left out; give box= to choose another piece)"))
                         .arg(box->left, 0, 'f', 0)
                         .arg(box->top, 0, 'f', 0)
                         .arg(box->right, 0, 'f', 0)
                         .arg(box->bottom, 0, 'f', 0)
                         .arg(box->right - box->left, 0, 'f', 0)
                         .arg(box->bottom - box->top, 0, 'f', 0);
            if (bg.share < 0.5) lines << QStringLiteral("  (the border is not one plain colour: a silhouette read this way is unreliable)");
            if (object.thinDropped > 0) lines << QStringLiteral("  (%1 px of thin lines touching it left out: an axis, grid lines)").arg(object.thinDropped);
            numbers["silhouette_px"] = QJsonArray{box->left, box->top, box->right, box->bottom};
            auto w = whereOf(vp, req, common);
            if (auto* where = std::get_if<Where>(&w)) {
                const double cy = (box->top + box->bottom) / 2, cx = (box->left + box->right) / 2;
                const auto l = onModel(ON_2dPoint(box->left, cy), where->plane), r = onModel(ON_2dPoint(box->right, cy), where->plane);
                const auto t = onModel(ON_2dPoint(cx, box->top), where->plane), b = onModel(ON_2dPoint(cx, box->bottom), where->plane);
                if (l && r && t && b) {
                    const double W = factor * l->DistanceTo(*r), H = factor * t->DistanceTo(*b);
                    lines << QStringLiteral("  in the model %1: %2 across x %3 up, through its middle (the centre at [%4, %5, %6])")
                                 .arg(where->said, n0(W), n0(H))
                                 .arg(n0((l->x + r->x) / 2), n0((l->y + r->y) / 2), n0((t->z + b->z) / 2));
                    numbers["silhouette_model"] = QJsonArray{W, H};
                }
            }
        }
    }
    if (!parallel && !common && !upp)
        lines << QStringLiteral("Perspective: a length is right only at the depth it is measured at; give plane=\"z=0\" for things on the ground, "
                                "\"z=<h>\" at a height, or at=[x, y, z] (a point at the part's depth). The view's camera must be the image's "
                                "(set_camera; reference_image op=camera).");
    return {{"ok", true}, {"text", lines.join(QLatin1Char('\n'))}, {"numbers", numbers}};
}

// ---- Card 39H1: reference_image op=widths: the object's width at positions along an axis of the image, read from
// the image alone (no model needed: the scene may be empty), before modelling. The edges are the object's mask's
// (every backdrop colour, thin lines touching it left out), taken in to the middles of the outline lines drawn there.
// Card 39J1: what one image cannot show: the size along the line of sight. Said plainly with widths and sections, with
// the clues there are: the camera's target (an image is usually framed round its object: the middle in depth is
// likely there), left-right symmetry of the widths read (a turned body's depth is its width; a box's is not known),
// how far the camera looks down (a top face seen at a slant: its ellipse or its corners give the depth), a second view.
// centreOffs: the widths' middles off the axis, pixels (empty: not read).
QString depthNote(ViewportWidget* vp, const std::vector<double>& centreOffs, QJsonObject& numbers)
{
    ON_3dVector look = vp->viewRay(QPointF(vp->width() / 2.0, vp->height() / 2.0)).Direction();
    if (!look.Unitize()) return {};
    const bool parallel = vp->view() != ViewportWidget::View::Perspective;
    const double ax = std::fabs(look.x), ay = std::fabs(look.y), az = std::fabs(look.z);
    const QString along = ax >= ay && ax >= az ? QStringLiteral("x") : ay >= az ? QStringLiteral("y") : QStringLiteral("z");
    const double down = std::asin(std::clamp(-look.z, -1.0, 1.0)) * 180 / ON_PI;  // > 0: looking down
    QStringList clues;
    QJsonArray cj;
    if (!parallel) {
        const ON_3dPoint t = vp->targetPoint();
        clues << QStringLiteral("the camera's target is [%1, %2, %3]: an image is usually framed round its object, so its middle in depth is likely "
                                "at the target's %4 = %5 (check by overlay: reference_image op=overlay gives the target's pixel and the object's)")
                     .arg(n0(t.x), n0(t.y), n0(t.z), along, n0(along == u"x" ? t.x : along == u"y" ? t.y : t.z));
        cj.append(QJsonObject{{"clue", "target"}, {"target", QJsonArray{t.x, t.y, t.z}}});
    }
    if (!centreOffs.empty()) {
        double worst = 0;
        for (double c : centreOffs) worst = std::max(worst, std::fabs(c));
        const bool sym = worst <= 2.0;
        clues << (sym ? QStringLiteral("the widths' middles stay on the axis (within %1 px): left-right symmetric; if the body is turned (round "
                                       "in plan: rims show as ellipses), its depth at each height is its width; if it is a box or a plate, symmetry "
                                       "says nothing about its depth").arg(worst, 0, 'f', 1)
                      : QStringLiteral("the widths' middles leave the axis by up to %1 px: not symmetric about it, so the depth cannot be taken "
                                       "from the width").arg(worst, 0, 'f', 1));
        cj.append(QJsonObject{{"clue", "symmetry"}, {"symmetric", sym}, {"max_centre_off_px", worst}});
    }
    if (std::fabs(down) >= 15 && along != u"z")
        clues << QStringLiteral("the camera looks %1 %2 deg: the %3 face shows at a slant; a circle or a corner on it gives the depth "
                                "(reference_image op=ellipse, or op=measure along=\"%4\")")
                     .arg(down > 0 ? QStringLiteral("down") : QStringLiteral("up")).arg(std::fabs(down), 0, 'f', 0)
                     .arg(down > 0 ? QStringLiteral("top") : QStringLiteral("bottom"), along);
    clues << QStringLiteral("a second image or view from the side (Right, Top) shows it directly");
    numbers["depth"] = QJsonObject{{"seen", false}, {"along", along}, {"looking_down_deg", down}, {"clues", cj}};
    QString s = QStringLiteral("Depth (along the line of sight, about %1 in the model) cannot be seen in one image: these widths say nothing about it. "
                               "With no evidence, take the conservative choice and write it as an assumption (plan assumptions=[{\"what\": "
                               "\"depth\", \"value\": ..., \"basis\": ...}]). Clues:").arg(along);
    for (const QString& c : clues) s += QStringLiteral("\n  - ") + c;
    return s;
}

// Card 39K-bug: how far in from an end of the object (at `sEnd` along the axis, going in by `inward` = +1 or -1) the
// middle of an end ellipse lies: a turned body's rim or foot seen from above or below shows as an ellipse, and its true
// end is that ellipse's middle, not the outline's tip. Near the end the squared half widths follow the ellipse's cap, a
// parabola in d (in from the tip) whose top is at the ellipse's middle: h^2 = c0 + c1 d + c2 d^2 is fitted on 0..D for
// growing D (from 8 px: the tip's drawn line is a pixel or two), and the first D its top does not pass is taken. 0 when
// there is no cap: the end does not narrow (a flat end in a parallel view), or the widths do not turn (a box's corner).
double endCapIn(const dn::RgbImage& img, const dn::ObjectMask& m, const ON_2dPoint& base, const ON_2dVector& dir, double sEnd, int inward,
                double extent, double back)
{
    std::vector<double> at;
    for (double d = 0.5; d <= 0.3 * extent; d += 1) at.push_back(sEnd + inward * d);
    if (at.size() < 10) return 0;
    const auto w = dn::widthsAcross(img, m, base, dir, at, back, true);
    std::vector<std::pair<double, double>> dh;  // d, h^2
    for (size_t i = 0; i < w.size(); ++i)
        if (w[i].found) dh.push_back({std::fabs(w[i].at - sEnd), 0.25 * w[i].width * w[i].width});
    for (size_t n = 8; n <= dh.size(); ++n) {
        // Least squares for h^2 = c0 + c1 d + c2 d^2 (normal equations, 3 x 3).
        double S[5] = {0, 0, 0, 0, 0}, T[3] = {0, 0, 0};
        for (size_t i = 0; i < n; ++i) {
            const double d = dh[i].first, y = dh[i].second;
            double pw = 1;
            for (int k = 0; k < 5; ++k) {
                S[k] += pw;
                if (k < 3) T[k] += pw * y;
                pw *= d;
            }
        }
        const double A[3][3] = {{S[0], S[1], S[2]}, {S[1], S[2], S[3]}, {S[2], S[3], S[4]}};
        auto det3 = [](const double M[3][3]) {
            return M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
                   M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
        };
        const double D = det3(A);
        if (std::fabs(D) < 1e-12) continue;
        double c[3];
        for (int k = 0; k < 3; ++k) {
            double B[3][3];
            for (int r = 0; r < 3; ++r)
                for (int col = 0; col < 3; ++col) B[r][col] = col == k ? T[r] : A[r][col];
            c[k] = det3(B) / D;
        }
        if (!(c[2] < 0) || !(c[1] > 0)) continue;  // not turning yet (or growing straight: a corner)
        const double top = -c[1] / (2 * c[2]);
        if (top > dh[n - 1].first) continue;     // the window has not reached the middle yet
        const double peak = c[0] + c[1] * top + c[2] * top * top;
        // A cap narrows to a tip: at the tip the width is well under the middle's.
        if (!(peak > 0) || c[0] > 0.5 * peak || top < 3) return 0;
        return top;
    }
    return 0;
}

QJsonObject widthsOnImage(const dn::Document& doc, ViewportWidget* vp, const QJsonObject& req, const QString& from = QString())
{
    QString why;
    if (req.value(QStringLiteral("path")).toString().trimmed().isEmpty() && !vp->viewBitmap())
        return refFail(QStringLiteral("op=widths reads a reference image: give path= (the image file) or place it in %1 first.").arg(vp->title()));
    const auto ref = refImageOf(req, vp, &why);
    if (!ref) return refFail(why);
    if (ref->image.isNull()) return refFail(QStringLiteral("op=widths reads the image's pixels: give path= (the image file)."));
    const dn::RgbImage img = rgbOf(ref->image);
    std::optional<dn::PixelBox> clip;
    if (req.contains(QStringLiteral("box"))) {
        clip = boxOf(req.value(QStringLiteral("box")));
        if (!clip) return refFail(QStringLiteral("box is [x1, y1, x2, y2], pixels of the image: only the object inside it is read."));
    }
    // Inside a box given round one thing, only lines up to 2 px across are left out (a thin rod of 5 px stays); else up
    // to 4 px (the world axes, grid lines).
    dn::ObjectMaskOptions mo;
    if (clip) mo.thin = 1;
    const dn::ObjectMask m = dn::objectMask(img, clip, mo);
    if (m.empty()) return refFail(QStringLiteral("nothing on the image differs from its backdrop%1: op=widths needs an object on a plain backdrop.").arg(clip ? QStringLiteral(" inside box") : QString()));
    const double back = dn::backdropLuma(img);
    const bool lineCorrect = req.value(QStringLiteral("line_width")).toString() != u"keep" && req.value(QStringLiteral("lines")).toBool(true);
    const double cx = (m.box.left + m.box.right) / 2, cy = (m.box.top + m.box.bottom) / 2;
    // The axis: vertical (up, from the object's bottom: heights), horizontal (from its left end), or two image points
    // (positions from the first, toward the second).
    ON_2dPoint base;
    ON_2dVector dir;
    QString axisSaid;
    bool fromObject = true;  // positions from the object's near end (else from the axis's first point)
    const QJsonValue av = req.value(QStringLiteral("axis"));
    if (av.isArray()) {
        const QJsonArray a = av.toArray();
        const auto p0 = a.size() == 2 ? pointOf(a.at(0)) : std::nullopt, p1 = a.size() == 2 ? pointOf(a.at(1)) : std::nullopt;
        if (!p0 || !p1 || p0->DistanceTo(*p1) < 1)
            return refFail(QStringLiteral("axis is \"vertical\", \"horizontal\" or two points of the image [[x1, y1], [x2, y2]] (from the base toward the top)."));
        base = *p0, dir = ON_2dVector(p1->x - p0->x, p1->y - p0->y);
        dir.Unitize();
        fromObject = false;
        axisSaid = QStringLiteral("the axis from [%1, %2] toward [%3, %4] px (positions from its first point)").arg(p0->x, 0, 'f', 0).arg(p0->y, 0, 'f', 0).arg(p1->x, 0, 'f', 0).arg(p1->y, 0, 'f', 0);
    } else {
        const QString a = av.toString(QStringLiteral("vertical")).trimmed().toLower();
        if (a == u"vertical" || a == u"up" || a == u"z") {
            base = ON_2dPoint(cx, 0), dir = ON_2dVector(0, -1);
            axisSaid = QStringLiteral("vertical through x %1 px (the middle of the object's box), heights from its bottom").arg(cx, 0, 'f', 0);
        } else if (a == u"horizontal" || a == u"x") {
            base = ON_2dPoint(0, cy), dir = ON_2dVector(1, 0);
            axisSaid = QStringLiteral("horizontal through y %1 px, from the object's left end").arg(cy, 0, 'f', 0);
        } else {
            return refFail(QStringLiteral("axis is \"vertical\", \"horizontal\" or two points of the image [[x1, y1], [x2, y2]] (not %1).").arg(a));
        }
    }
    // The object's extent along the axis, its ends taken in to the outline lines drawn there.
    auto [lo, hi] = dn::maskExtentAlong(m, base, dir);
    if (lineCorrect && hi - lo > 6) {
        const ON_2dVector n(-dir.y, dir.x);
        for (int end = 0; end < 2; ++end) {
            const double s = end == 0 ? lo : hi;
            const double probe = end == 0 ? lo + 2 : hi - 2;
            const auto row = dn::widthsAcross(img, m, base, dir, {probe}, back, false);
            if (row.empty() || !row[0].found) continue;
            const double off = row[0].centreOff;
            const ON_2dPoint q(base.x + s * dir.x + off * n.x, base.y + s * dir.y + off * n.y);
            const ON_2dVector in = end == 0 ? dir : ON_2dVector(-dir.x, -dir.y);
            if (const auto e = dn::edgeFromOutside(img, q, in, std::min(10.0, 0.45 * (hi - lo)), back)) {
                if (end == 0) lo += e->at;
                else hi -= e->at;
            }
        }
    }
    // Card 39K-bug: with known={"height": H} the scale is taken between the object's true ends: an end that shows as an
    // ellipse (a turned body's rim, its foot, in perspective) ends at the ellipse's middle, not at its outline's tip
    // (the whole outline's height read a vase about 10 % small).
    QString endsSaid;
    double axisShort = 1;  // the axis's length on the image over its true length (cos of its lean toward the eye)
    {
        const QJsonObject k = req.value(QStringLiteral("known")).toObject();
        if (req.contains(QStringLiteral("known")) && !req.contains(QStringLiteral("units_per_px")) &&
            k.value(QStringLiteral("height")).toDouble(k.value(QStringLiteral("extent")).toDouble()) > 0 && hi - lo > 20) {
            const double inLo = endCapIn(img, m, base, dir, lo, +1, hi - lo, back);
            const double inHi = endCapIn(img, m, base, dir, hi, -1, hi - lo, back);
            if (inLo > 0 || inHi > 0) {
                const ON_2dVector n(-dir.y, dir.x);
                double halfLo = 0, halfHi = 0;
                auto middleAt = [&](double s, double& half) {
                    const auto row = dn::widthsAcross(img, m, base, dir, {s}, back, true);
                    const double off = !row.empty() && row[0].found ? row[0].centreOff : 0;
                    half = !row.empty() && row[0].found ? row[0].width / 2 : 0;
                    return ON_2dPoint(base.x + s * dir.x + off * n.x, base.y + s * dir.y + off * n.y);
                };
                const ON_2dPoint a = middleAt(lo + inLo, halfLo), b = middleAt(hi - inHi, halfHi);
                // The ellipses' half axes say how far the axis leans toward the eye: b / a = sin(lean) for a circle; the axis
                // shows shortened by cos(lean) on the image, the widths across do not.
                double sum = 0;
                int ends = 0;
                if (inLo > 0 && halfLo > inLo) sum += inLo / halfLo, ++ends;
                if (inHi > 0 && halfHi > inHi) sum += inHi / halfHi, ++ends;
                const double r = ends ? sum / ends : 0;
                axisShort = std::sqrt(std::max(0.0, 1 - r * r));
                endsSaid = QStringLiteral("the ends taken at the middles of the end ellipses, [%1, %2] and [%3, %4] px (%5 and %6 px in from the "
                                          "outline's tips: a turned body's rim and foot show as ellipses); their half axes (%7 to 1) say the axis "
                                          "leans %8 deg toward the eye, so it shows %9 of its length")
                               .arg(a.x, 0, 'f', 1).arg(a.y, 0, 'f', 1).arg(b.x, 0, 'f', 1).arg(b.y, 0, 'f', 1).arg(inLo, 0, 'f', 1).arg(inHi, 0, 'f', 1)
                               .arg(r, 0, 'f', 2).arg(std::asin(std::min(1.0, r)) * 180 / M_PI, 0, 'f', 0).arg(axisShort, 0, 'f', 3);
                lo += inLo, hi -= inHi;
            } else {
                endsSaid = QStringLiteral("the ends taken at the outline's tips (no end ellipse seen: flat ends)");
            }
        }
    }
    const double extent = hi - lo;
    const double s0 = fromObject ? lo : 0;
    // The scale: units_per_px, known={"points": [[..], [..]], "length": L} (snapped to the edges there), or
    // known={"height": H} (the object's extent along the axis).
    std::optional<double> upp;
    double scaleRel = 0;
    QString scaleSaid;
    if (req.contains(QStringLiteral("units_per_px"))) {
        const double v = req.value(QStringLiteral("units_per_px")).toDouble();
        if (!(v > 0)) return refFail(QStringLiteral("units_per_px is the model length of one image pixel (> 0)."));
        upp = v;
        scaleSaid = QStringLiteral("%1 a pixel (units_per_px)").arg(v, 0, 'g', 4);
    } else if (req.contains(QStringLiteral("known"))) {
        const QJsonObject k = req.value(QStringLiteral("known")).toObject();
        const double H = k.value(QStringLiteral("height")).toDouble(k.value(QStringLiteral("extent")).toDouble());
        const double L = k.value(QStringLiteral("length")).toDouble();
        const QJsonArray pts = k.value(QStringLiteral("points")).toArray();
        if (H > 0) {
            upp = H * axisShort / std::max(extent, 1e-9);  // card 39K-bug: the widths across are not shortened, the axis is
            scaleRel = std::hypot(0.4, 0.4) / std::max(extent, 1e-9);
            scaleSaid = QStringLiteral("the object's extent along the axis, %1 px, is %2 (known height)").arg(extent, 0, 'f', 1).arg(n0(H)) + (endsSaid.isEmpty() ? QString() : QStringLiteral("; ") + endsSaid);
        } else if (pts.size() == 2 && L > 0) {
            auto a = pointOf(pts.at(0)), b = pointOf(pts.at(1));
            if (!a || !b || a->DistanceTo(*b) < 1) return refFail(QStringLiteral("known.points is [[x1, y1], [x2, y2]], two different pixels of the image."));
            ON_2dVector d(b->x - a->x, b->y - a->y);
            d.Unitize();
            double ea = 1, eb = 1;
            if (req.value(QStringLiteral("snap")).toBool(true)) {
                if (const auto e = dn::snapEdge(img, *a, d, 6, back)) *a = ON_2dPoint(a->x + e->at * d.x, a->y + e->at * d.y), ea = e->line ? std::max(0.25, 0.2 * e->lineWidth) : 0.5;
                if (const auto e = dn::snapEdge(img, *b, d, 6, back)) *b = ON_2dPoint(b->x + e->at * d.x, b->y + e->at * d.y), eb = e->line ? std::max(0.25, 0.2 * e->lineWidth) : 0.5;
            }
            upp = L / std::max(a->DistanceTo(*b), 1e-9);
            scaleRel = std::hypot(ea, eb) / std::max(a->DistanceTo(*b), 1e-9);
            scaleSaid = QStringLiteral("%1 px between [%2, %3] and [%4, %5] (snapped to the edges there) is %6").arg(a->DistanceTo(*b), 0, 'f', 1)
                            .arg(a->x, 0, 'f', 1).arg(a->y, 0, 'f', 1).arg(b->x, 0, 'f', 1).arg(b->y, 0, 'f', 1).arg(n0(L));
        } else {
            return refFail(QStringLiteral("known is {\"height\": H} (the object's extent along the axis) or {\"points\": [[x1, y1], [x2, y2]], \"length\": L}."));
        }
    }
    const QString u = unitsName(doc.units());
    // The positions: positions=[...] (model units with a scale, else pixels; from the object's near end, or the axis's first
    // point), fractions=[...] of the object's extent, else count= evenly (default 5).
    std::vector<double> at;
    std::vector<QString> said;
    const QJsonArray atList = req.contains(QStringLiteral("positions")) ? req.value(QStringLiteral("positions")).toArray() : req.value(QStringLiteral("at")).toArray();
    const QJsonArray fr = req.value(QStringLiteral("fractions")).toArray();
    if (!atList.isEmpty()) {
        for (const auto& v : atList) {
            if (!v.isDouble()) return refFail(QStringLiteral("positions is a list of numbers: places along the axis (%1).").arg(upp ? u : QStringLiteral("pixels")));
            at.push_back(s0 + (upp ? v.toDouble() * axisShort / *upp : v.toDouble()));  // heights: along the shortened axis
            said.push_back(upp ? QStringLiteral("%1 %2").arg(n0(v.toDouble()), u) : QStringLiteral("%1 px").arg(v.toDouble(), 0, 'f', 1));
        }
    } else if (!fr.isEmpty()) {
        for (const auto& v : fr) {
            at.push_back(lo + v.toDouble() * extent);
            said.push_back(QStringLiteral("%1 of its extent").arg(v.toDouble(), 0, 'f', 2));
        }
    } else {
        const int count = std::clamp(req.value(QStringLiteral("count")).toInt(5), 1, 50);
        for (int i = 0; i < count; ++i) {
            const double f = (i + 0.5) / count;
            at.push_back(lo + f * extent);
            said.push_back(QStringLiteral("%1 of its extent").arg(f, 0, 'f', 2));
        }
    }
    const auto widths = dn::widthsAcross(img, m, base, dir, at, back, lineCorrect);
    QStringList lines;
    lines << QStringLiteral("Widths read from the image alone (no model used: the scene may be empty), %1 (%2 x %3 px): the object where it differs "
                            "from its backdrop%4, across %5.")
                 .arg(ref->path.isEmpty() ? QStringLiteral("the image") : QFileInfo(ref->path).fileName())
                 .arg(img.width)
                 .arg(img.height)
                 .arg(clip ? QStringLiteral(" inside box") : QString())
                 .arg(axisSaid);
    lines << QStringLiteral("Its extent along the axis: %1 px (%2 to %3 from the axis's start%4)%5.")
                 .arg(extent, 0, 'f', 1)
                 .arg(lo, 0, 'f', 1)
                 .arg(hi, 0, 'f', 1)
                 .arg(lineCorrect ? QStringLiteral(", ends at the middles of the lines drawn there") : QString())
                 .arg(upp ? QStringLiteral(" = %1 %2").arg(n0(extent * *upp / axisShort), u) : QString());
    lines << (upp ? QStringLiteral("Scale: %1: 1 px = %2 %3 (+- %4%).").arg(scaleSaid).arg(*upp, 0, 'g', 4).arg(u).arg(scaleRel * 100, 0, 'f', 1)
                  : QStringLiteral("No scale: widths in image pixels (known={\"height\": H} the object's extent along the axis, or known={\"points\": "
                                   "[[x1, y1], [x2, y2]], \"length\": L}, or units_per_px= turns them into %1).").arg(u));
    QJsonArray out;
    for (size_t i = 0; i < widths.size(); ++i) {
        const dn::ImageWidth& w = widths[i];
        const double pos = w.at - s0;
        QJsonObject o{{"at_px", pos}, {"fraction", extent > 0 ? (w.at - lo) / extent : 0.0}, {"found", w.found}};
        if (upp) o["at"] = pos * *upp / axisShort;
        QString line = QStringLiteral("- at %1 (%2 px%3):").arg(said[i]).arg(pos, 0, 'f', 1)
                           .arg(fromObject ? QStringLiteral(" from its end, %1 of its extent").arg(extent > 0 ? (w.at - lo) / extent : 0.0, 0, 'f', 2) : QString());
        if (!w.found) {
            lines << line + QStringLiteral(" the object is not there (outside it, or a gap)");
            out.append(o);
            continue;
        }
        const double err = upp ? std::hypot(w.err * *upp, w.width * *upp * scaleRel) : 0;
        line += QStringLiteral(" %1 px +- %2").arg(w.width, 0, 'f', 1).arg(w.err, 0, 'f', 1);
        if (upp) line += QStringLiteral(" = %1 +- %2 %3").arg(n0(w.width * *upp), n0(err), u);
        line += QStringLiteral("; edges [%1, %2] and [%3, %4] px").arg(w.left.x, 0, 'f', 1).arg(w.left.y, 0, 'f', 1).arg(w.right.x, 0, 'f', 1).arg(w.right.y, 0, 'f', 1);
        if (w.lineLeft > 0 || w.lineRight > 0)
            line += QStringLiteral(" (the mask read %1 px: the outline lines, %2 and %3 px wide, taken in by half each)").arg(w.rawWidth, 0, 'f', 1).arg(w.lineLeft, 0, 'f', 1).arg(w.lineRight, 0, 'f', 1);
        if (w.pieces > 1) line += QStringLiteral("; %1 pieces on this line, outer edges").arg(w.pieces);
        if (std::fabs(w.centreOff) >= 1) line += QStringLiteral("; its middle %1 px %2 of the axis").arg(std::fabs(w.centreOff), 0, 'f', 1).arg(w.centreOff > 0 ? QStringLiteral("right") : QStringLiteral("left"));
        lines << line;
        o["width_px"] = w.width;
        o["raw_px"] = w.rawWidth;
        o["err_px"] = w.err;
        o["left"] = QJsonArray{w.left.x, w.left.y};
        o["right"] = QJsonArray{w.right.x, w.right.y};
        o["line_px"] = QJsonArray{w.lineLeft, w.lineRight};
        o["centre_off_px"] = w.centreOff;
        o["pieces"] = w.pieces;
        if (upp) o["width"] = w.width * *upp, o["err"] = err;
        out.append(o);
    }
    lines << QStringLiteral("These are readings of the image only, in 2D: in a parallel view (Front, Right) they are the object's widths; in perspective a "
                            "width is right only at the depth of the known length. Use them in the plan before building; view_proportions sections= "
                            "compares a model with the image afterwards.");
    QJsonObject numbers{{"image_only", true}, {"widths", out}, {"extent_px", extent}, {"axis", QJsonObject{{"base", QJsonArray{base.x + s0 * dir.x, base.y + s0 * dir.y}}, {"dir", QJsonArray{dir.x, dir.y}}}}};
    if (upp) numbers["units_per_px"] = *upp, numbers["extent"] = extent * *upp / axisShort;
    {  // card 39J1: the depth is not in the image: said, with the clues there are
        std::vector<double> offs;
        for (const dn::ImageWidth& w : widths)
            if (w.found) offs.push_back(w.centreOff);
        lines << depthNote(vp, offs, numbers);
    }
    QString text = lines.join(QLatin1Char('\n'));
    if (!from.isEmpty()) text = from + QLatin1Char('\n') + text;
    return {{"ok", true}, {"text", text}, {"numbers", numbers}};
}

// ---- Card 39F: ellipses on the image, and the circle or ellipse in space they show.

QString v3(const ON_3dVector& v)
{
    auto c = [](double x) { return std::fabs(x) < 5e-4 ? QStringLiteral("0") : QString::number(x, 'f', 3); };
    return QStringLiteral("[%1, %2, %3]").arg(c(v.x), c(v.y), c(v.z));
}
QString p3(const ON_3dPoint& p) { return QStringLiteral("[%1, %2, %3]").arg(n0(p.x), n0(p.y), n0(p.z)); }

// The axis nearest a direction and the angle to it.
QString nearestAxis(const ON_3dVector& n)
{
    const double ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
    const double m = std::max({ax, ay, az});
    const QString name = m == az ? QStringLiteral("z") : m == ay ? QStringLiteral("y") : QStringLiteral("x");
    return QStringLiteral("%1 deg from the %2 axis").arg(std::acos(std::min(1.0, m)) * 180 / M_PI, 0, 'f', 1).arg(name);
}

std::optional<ON_3dVector> directionOf(const QJsonValue& v)
{
    if (v.isString()) {
        const QString s = v.toString().trimmed().toLower().remove(QLatin1Char('+'));
        if (s == u"x") return ON_3dVector(1, 0, 0);
        if (s == u"y") return ON_3dVector(0, 1, 0);
        if (s == u"z") return ON_3dVector(0, 0, 1);
        return std::nullopt;
    }
    const QJsonArray a = v.toArray();
    if (a.size() != 3) return std::nullopt;
    ON_3dVector d(a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble());
    if (!d.Unitize()) return std::nullopt;
    return d;
}

std::optional<dn::OutlineSide> sideOf(const QString& s)
{
    if (s.isEmpty() || s == u"all") return dn::OutlineSide::All;
    if (s == u"top") return dn::OutlineSide::Top;
    if (s == u"bottom") return dn::OutlineSide::Bottom;
    if (s == u"left") return dn::OutlineSide::Left;
    if (s == u"right") return dn::OutlineSide::Right;
    return std::nullopt;
}

constexpr double kEdgeInset = 1.5;  // DNURBS draws edges about 2 px wide; measured on its own renders (card 39F)
// The ellipse on the image: from points=[[x, y], ...] (5 or more, pixels of the image), else fitted to the outline of
// what differs from the image's plain background inside box= (all of it, or side=top / bottom / left / right).
struct ImageEllipse {
    dn::Ellipse2d e;
    double rms = 0;
    int used = 0, given = 0;
    QString from;
    std::vector<ON_2dPoint> pts;  // the points it was fitted to
    bool fitted = true;           // false: no ellipse (an along_first rim needs only the points)
    double inset = 0;             // how far outside the true outline the points lie (the drawn edge line)
};
std::variant<ImageEllipse, QString> imageEllipseOf(const QJsonObject& o, const RefImage* ref, const dn::RgbImage* img, const dn::ImageBackground* bg,
                                                   const std::optional<dn::PixelBox>& defaultBox, std::optional<dn::OutlineSide> defaultSide = std::nullopt)
{
    ImageEllipse r;
    if (o.contains(QStringLiteral("points"))) {
        std::vector<ON_2dPoint> pts;
        for (const auto& v : o.value(QStringLiteral("points")).toArray())
            if (auto p = pointOf(v)) pts.push_back(*p);
        if (pts.size() < 5) return QStringLiteral("points: 5 or more points on the ellipse's outline ([[x, y], ...], pixels of the image).");
        const auto e = pts.size() >= 12 ? dn::fitEllipseRobust(pts, &r.rms, &r.used, 1.5) : dn::fitEllipse(pts, &r.rms);
        if (!e) return QStringLiteral("points: they make no ellipse (on a line, or a hyperbola's shape): give points round more of it.");
        r.e = *e, r.given = int(pts.size()), r.used = pts.size() >= 12 ? r.used : int(pts.size());
        r.from = QStringLiteral("your %1 points").arg(pts.size());
        r.pts = pts;
        return r;
    }
    if (!ref || !img || img->empty())
        return QStringLiteral("give points=[[x, y], ...] on the ellipse (5 or more), or path= an image (or one placed in the view) to fit its outline.");
    const auto box = o.contains(QStringLiteral("box")) ? boxOf(o.value(QStringLiteral("box"))) : defaultBox;
    if (o.contains(QStringLiteral("box")) && !box) return QStringLiteral("box is [x1, y1, x2, y2], pixels of the image.");
    const QString sideText = o.value(QStringLiteral("side")).toString().trimmed().toLower();
    auto side = sideText.isEmpty() && defaultSide ? defaultSide : sideOf(sideText);
    if (!side) return QStringLiteral("side is all, top, bottom, left or right (not %1).").arg(sideText);
    const auto pts = dn::pieceOutline(*img, *bg, box, *side);
    const double inset = o.value(QStringLiteral("edge_inset")).toDouble(kEdgeInset);
    if (pts.size() < 8) return QStringLiteral("nothing that differs from the background%1 to fit an ellipse to.").arg(box ? QStringLiteral(" inside box") : QString());
    const auto e = dn::fitEllipseRobust(pts, &r.rms, &r.used, 1.0, *side == dn::OutlineSide::All ? 0.0 : 0.6);
    r.pts = pts;
    static const char* names[] = {"all", "top", "bottom", "left", "right"};
    r.from = QStringLiteral("the outline (%1) of what differs from the background%2").arg(QLatin1String(names[int(*side)]), box ? QStringLiteral(" inside box") : QString());
    if (!e && (o.value(QStringLiteral("along_first")).toBool() || o.contains(QStringLiteral("centre_on")) || o.contains(QStringLiteral("center_on")))) {
        r.fitted = false, r.given = int(pts.size()), r.inset = inset;
        return r;
    }
    if (!e) return QStringLiteral("the outline%1 makes no ellipse: give box= round the one round thing, side= the side where its outline is the ellipse's, or points=.")
                       .arg(box ? QStringLiteral(" inside box") : QString());
    r.e = *e, r.given = int(pts.size());
    // The outline read from the pixels lies on the outer side of the drawn edge line: taken in by about a pixel and a half.
    r.inset = inset;
    if (r.e.b > 4 * inset) r.e.a -= inset, r.e.b -= inset;
    return r;
}

// One ellipse carried into space under the assumption given: plane="z=h" (on that plane); normal="x"|"y"|"z"|[...]
// with its depth from touches="z=0" (its lowest point there), radius=R (its long half axis), at=[x, y, z] (its plane
// through that point), else the view's target; circle=true (a true circle: its normal found, two in general).
struct SpaceAnswer {
    std::vector<dn::SpaceEllipse> found;  // the first is the one used for distances
    QStringList lines;
    QJsonArray json;
};
std::variant<SpaceAnswer, QString> ellipseInSpace(ViewportWidget* vp, const dn::Ellipse2d& e, const dn::PixelRay& ray, const QJsonObject& o)
{
    SpaceAnswer out;
    const bool parallel = vp->view() != ViewportWidget::View::Perspective;
    const bool circle = o.value(QStringLiteral("circle")).toBool();
    std::optional<ON_3dVector> normal;
    if (o.contains(QStringLiteral("normal"))) {
        normal = directionOf(o.value(QStringLiteral("normal")));
        if (!normal) return QStringLiteral("normal is x, y, z or [dx, dy, dz] (the direction square to the ellipse's plane).");
    }
    // The depth: touches, radius, at, else the view's target.
    std::optional<ON_Plane> touch;
    if (o.contains(QStringLiteral("touches"))) {
        touch = axisPlane(o.value(QStringLiteral("touches")).toString());
        if (!touch) return QStringLiteral("touches is \"z=<h>\", \"x=..\" or \"y=..\": the plane its lowest point (smallest value) lies on.");
    }
    const double radius = o.value(QStringLiteral("radius")).toDouble();
    std::optional<ON_3dPoint> at;
    if (o.contains(QStringLiteral("at"))) {
        const QJsonArray a = o.value(QStringLiteral("at")).toArray();
        if (a.size() != 3) return QStringLiteral("at is a point [x, y, z] its plane passes through.");
        at = ON_3dPoint(a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble());
    }
    const ON_3dPoint through = at ? *at : vp->targetPoint();
    // The plane of normal n at the depth asked: its offset along n.
    auto depthFor = [&](const ON_3dVector& n, QString* said) -> std::optional<double> {
        const double d0 = ON_3dVector(through) * n;
        if (touch) {
            const ON_3dVector m = touch->zaxis;
            const double c = ON_3dVector(touch->origin) * m;
            *said = QStringLiteral("its lowest point on %1").arg(o.value(QStringLiteral("touches")).toString().remove(QLatin1Char(' ')));
            if (std::fabs(n * m) > 0.999) {  // the plane is the touching plane itself
                return c * (n * m > 0 ? 1 : -1);
            }
            return dn::solvePlaneOffset(e, ray, n, d0, [&](const dn::SpaceEllipse& s) -> std::optional<double> { return s.lowest(m) - c; });
        }
        if (radius > 0) {
            *said = QStringLiteral("its long half axis %1 (your radius)").arg(n0(radius));
            if (parallel) return d0;
            return dn::solvePlaneOffset(e, ray, n, d0, [&](const dn::SpaceEllipse& s) -> std::optional<double> { return s.a - radius; });
        }
        *said = at ? QStringLiteral("its plane through %1").arg(p3(*at))
                   : QStringLiteral("its plane through the view's target %1 (a guess: in perspective the sizes scale with that depth, the "
                                    "ratio b/a and the directions do not; give touches=, radius= or at= to fix it)")
                         .arg(p3(through));
        if (parallel && !at) *said = QStringLiteral("a parallel view (its depth does not change its size)");
        return d0;
    };
    auto describe = [&](const dn::SpaceEllipse& s, const QString& head, const QString& said) {
        out.lines << QStringLiteral("  %1, %2: centre %3, half axes %4 x %5 (b/a %6%7), the long one along %8; normal %9 (%10)")
                         .arg(head, said, p3(s.centre), n0(s.a), n0(s.b))
                         .arg(s.b / s.a, 0, 'f', 3)
                         .arg(s.b / s.a > 0.98 ? QStringLiteral(": round") : s.b / s.a < 0.9 ? QStringLiteral(": flat, not a circle") : QString())
                         .arg(v3(s.major), v3(s.normal), nearestAxis(s.normal));
        out.lines << QStringLiteral("    across x, y, z: %1 x %2 x %3").arg(n0(2 * s.halfExtent(ON_3dVector(1, 0, 0))), n0(2 * s.halfExtent(ON_3dVector(0, 1, 0))),
                                                                          n0(2 * s.halfExtent(ON_3dVector(0, 0, 1))));
        out.json.append(QJsonObject{{"centre", QJsonArray{s.centre.x, s.centre.y, s.centre.z}},
                                    {"a", s.a},
                                    {"b", s.b},
                                    {"major", QJsonArray{s.major.x, s.major.y, s.major.z}},
                                    {"normal", QJsonArray{s.normal.x, s.normal.y, s.normal.z}},
                                    {"extent", QJsonArray{2 * s.halfExtent(ON_3dVector(1, 0, 0)), 2 * s.halfExtent(ON_3dVector(0, 1, 0)),
                                                          2 * s.halfExtent(ON_3dVector(0, 0, 1))}},
                                    {"how", head}});
        out.found.push_back(s);
    };
    if (o.contains(QStringLiteral("plane"))) {
        const auto pl = axisPlane(o.value(QStringLiteral("plane")).toString());
        if (!pl) return QStringLiteral("plane is \"z=<height>\", \"x=<value>\" or \"y=<value>\".");
        const auto s = dn::ellipseOnPlane(e, ray, *pl);
        if (!s) return QStringLiteral("the view's rays through the ellipse do not reach that plane (seen edge on, or behind the camera).");
        describe(*s, QStringLiteral("measured, assuming it lies on %1").arg(o.value(QStringLiteral("plane")).toString().remove(QLatin1Char(' '))), QStringLiteral("by the camera"));
        if (circle) out.lines << QStringLiteral("    (circle=true: on that plane it is %1)").arg(s->b / s->a > 0.98 ? QStringLiteral("round, as assumed") : QStringLiteral("not round: the plane or the camera is off, or it is no circle"));
        return out;
    }
    if (normal) {
        QString said;
        const auto d = depthFor(*normal, &said);
        if (!d) return QStringLiteral("no plane of that normal puts the ellipse where touches / radius say (check the camera matches the image).");
        const auto s = dn::ellipseOnPlane(e, ray, ON_Plane(ON_3dPoint(*d * *normal), *normal));
        if (!s) return QStringLiteral("the view's rays through the ellipse do not reach a plane of that normal (it is seen edge on).");
        describe(*s, QStringLiteral("assuming its plane is square to %1").arg(v3(*normal)), said);
        if (circle) out.lines << QStringLiteral("    (circle=true: with that normal it is %1)").arg(s->b / s->a > 0.98 ? QStringLiteral("round, as assumed") : QStringLiteral("not round: the normal or the camera is off, or it is no circle"));
        return out;
    }
    if (circle) {
        const auto normals = dn::circleNormals(e, ray, through);
        if (normals.empty()) return QStringLiteral("no plane cuts the camera's cone through this ellipse in a circle (check the camera matches the image).");
        if (normals.size() > 1)
            out.lines << QStringLiteral("  one image ellipse fits two tilts of a circle (mirror images about the line of sight); both are below, the one "
                                        "nearer an axis first: pick by what the object is (a wheel's axle is horizontal, a table top's normal is z), or give normal=.");
        std::vector<dn::CircleNormal> sorted = normals;
        auto axisness = [](const ON_3dVector& n) { return std::max({std::fabs(n.x), std::fabs(n.y), std::fabs(n.z)}); };
        std::sort(sorted.begin(), sorted.end(), [&](const auto& a, const auto& b) { return axisness(a.normal) > axisness(b.normal); });
        int k = 0;
        for (const auto& c : sorted) {
            QString said;
            const auto d = depthFor(c.normal, &said);
            if (!d) continue;
            const auto s = dn::ellipseOnPlane(e, ray, ON_Plane(ON_3dPoint(*d * c.normal), c.normal));
            if (!s) continue;
            describe(*s, QStringLiteral("assuming a true circle (normal %1 of %2)").arg(++k).arg(sorted.size()), said);
        }
        if (out.found.empty()) return QStringLiteral("no plane of the circle's normals puts it where touches / radius say.");
        return out;
    }
    out.lines << QStringLiteral("  in space: give an assumption: plane=\"z=<h>\" (it lies on that plane), normal=\"x\"|\"y\"|\"z\" (its plane is square to "
                                "that axis) with touches=\"z=0\" / radius= / at= for its depth, or circle=true (a true circle: its normal is worked out).");
    return out;
}

// reference_image op=ellipse: one ellipse, or several (ellipses=[{label, points | box + side, plane | normal | circle ...}]).
QJsonObject ellipseOnImage(ViewportWidget* vp, const dn::Document& doc, const QJsonObject& req)
{
    QString why;
    std::optional<RefImage> ref;
    if (!req.value(QStringLiteral("path")).toString().isEmpty() || vp->viewBitmap() || req.contains(QStringLiteral("image_size"))) {
        ref = refImageOf(req, vp, &why);
        if (!ref) return refFail(why);
    }
    if (!ref) return refFail(QStringLiteral("op=ellipse needs the image: path= (or one placed in the view), or image_size=[w, h] with points= (its pixel size)."));
    std::optional<dn::RgbImage> img;
    dn::ImageBackground bg;
    if (!ref->image.isNull()) img = rgbOf(ref->image), bg = dn::imageBackground(*img);
    const dn::ImageFit fit = dn::ImageFit::of(ref->width, ref->height, vp->width(), vp->height());
    const dn::PixelRay ray = [vp, fit](const ON_2dPoint& p) {
        const ON_2dPoint v = fit.toView(p);
        return vp->viewRay(QPointF(v.x, v.y));
    };
    std::vector<std::pair<QString, QJsonObject>> specs;
    static const char* inherit[] = {"points", "box", "side", "plane", "normal", "circle", "touches", "radius", "at", "edge_inset",
                                    "axis", "centre_on", "center_on", "units_per_px"};  // the last four: card 39H1
    const QJsonArray list = req.value(QStringLiteral("ellipses")).toArray();
    if (list.isEmpty()) {
        specs.emplace_back(QStringLiteral("ellipse"), req);
    } else {
        for (qsizetype i = 0; i < list.size(); ++i) {
            QJsonObject o = list.at(i).toObject();
            for (const char* k : inherit)
                if (!o.contains(QLatin1String(k)) && req.contains(QLatin1String(k)) && QLatin1String(k) != QLatin1String("points") &&
                    QLatin1String(k) != QLatin1String("box"))
                    o[QLatin1String(k)] = req.value(QLatin1String(k));
            specs.emplace_back(o.value(QStringLiteral("label")).toString(QStringLiteral("ellipse %1").arg(i + 1)), o);
        }
    }
    QStringList lines;
    lines << QStringLiteral("%1 (%2 x %3 px) fitted into %4; lengths in %5. The view's camera must be the image's (set_camera, op=camera).")
                 .arg(ref->path.isEmpty() ? QStringLiteral("the image") : QFileInfo(ref->path).fileName())
                 .arg(ref->width, 0, 'f', 0)
                 .arg(ref->height, 0, 'f', 0)
                 .arg(vp->title(), unitsName(doc.units()));
    if (img && bg.share < 0.5)
        lines << QStringLiteral("Warning: the image's border is not one plain colour (%1% is): an outline read from its pixels is unreliable on a gradient or a "
                                "photo; give points= on the ellipse instead.")
                     .arg(int(std::lround(bg.share * 100)));
    // Without box=: inside the model's box in the view grown by a quarter (the view's label and axis icon left out), or
    // the whole image when the model is empty.
    std::optional<dn::PixelBox> modelBox;
    {
        ON_BoundingBox mb;
        for (const dn::Object& ob : doc.objects()) {
            const ON_BoundingBox b = dn::objectBox(doc, ob);
            if (b.IsValid()) mb.Union(b);
        }
        if (mb.IsValid()) {
            ON_3dPoint corners[8];
            mb.GetCorners(corners);
            const dn::Projector project = vp->projector();
            double l = 1e300, t = 1e300, r = -1e300, b = -1e300;
            for (const ON_3dPoint& c : corners) {
                const ON_2dPoint q = fit.toImage(project(c));
                if (!std::isfinite(q.x) || !std::isfinite(q.y)) continue;
                l = std::min(l, q.x), r = std::max(r, q.x), t = std::min(t, q.y), b = std::max(b, q.y);
            }
            if (r > l && b > t) modelBox = dn::PixelBox{l - (r - l) / 4, t - (b - t) / 4, r + (r - l) / 4, b + (b - t) / 4};
        }
    }
    QJsonArray out;
    std::vector<std::pair<QString, dn::SpaceEllipse>> placed;
    for (const auto& [label, o] : specs) {
        if (!o.contains(QStringLiteral("box")) && !o.contains(QStringLiteral("points")) && img)
            lines << QStringLiteral("(%1: no box given: read %2; give box= round the round thing to leave the rest out)")
                         .arg(label, modelBox ? QStringLiteral("inside the model's box in the view, grown by a quarter") : QStringLiteral("in the whole image"));
        auto ie = imageEllipseOf(o, &*ref, img ? &*img : nullptr, &bg, modelBox);
        if (auto* bad = std::get_if<QString>(&ie)) return refFail(label + QStringLiteral(": ") + *bad);
        ImageEllipse& im = std::get<ImageEllipse>(ie);
        // Card 39H1: centre_on=[[x, y, z], [x, y, z]] (a model axis, e.g. a revolved body's): a circle square to it with
        // its centre on it, fitted to the points through the view's camera: its height along the axis, read at once.
        if (o.contains(QStringLiteral("centre_on")) || o.contains(QStringLiteral("center_on"))) {
            const QJsonArray a = o.contains(QStringLiteral("centre_on")) ? o.value(QStringLiteral("centre_on")).toArray() : o.value(QStringLiteral("center_on")).toArray();
            auto p3of = [](const QJsonValue& v) -> std::optional<ON_3dPoint> {
                const QJsonArray q = v.toArray();
                if (q.size() != 3) return std::nullopt;
                return ON_3dPoint(q.at(0).toDouble(), q.at(1).toDouble(), q.at(2).toDouble());
            };
            const auto A = a.size() == 2 ? p3of(a.at(0)) : std::nullopt, B = a.size() == 2 ? p3of(a.at(1)) : std::nullopt;
            if (!A || !B || A->DistanceTo(*B) <= 0)
                return refFail(label + QStringLiteral(": centre_on is a line of the model, two points [[x1, y1, z1], [x2, y2, z2]] (a revolved body's axis: [[0, 0, 0], [0, 0, 1]])."));
            ON_3dVector axis = *B - *A;
            axis.Unitize();
            const dn::Projector project = vp->projector();
            const auto toImage = [&](const ON_3dPoint& X) {
                const ON_2dPoint q = project(X);
                return std::isfinite(q.x) && std::isfinite(q.y) ? fit.toImage(q) : q;
            };
            const bool sidedC = o.contains(QStringLiteral("side")) && o.value(QStringLiteral("side")).toString() != u"all";
            const auto c = dn::fitCircleOnAxis(im.pts, toImage, *A, axis, std::nullopt, 0, sidedC ? 0.6 : 0.0);
            QJsonObject j{{"label", label}};
            if (!c) {
                lines << QStringLiteral("- %1: no circle on that axis fits %2 (check the view's camera is the image's, and box= / side=).").arg(label, im.from);
                j["error"] = QStringLiteral("no fit");
                out.append(j);
                continue;
            }
            // The outline read from the pixels lies a little outside the drawn edge line: the radius taken in by that.
            double r = c->r;
            if (im.inset > 0) {
                const ON_3dPoint C = *A + c->h * axis;
                ON_3dVector side;
                side.PerpendicularTo(axis);
                side.Unitize();
                const double px = toImage(C).DistanceTo(toImage(C + r * side));
                if (px > 4 * im.inset) r *= (px - im.inset) / px;
            }
            const ON_3dPoint C = *A + c->h * axis;
            lines << QStringLiteral("- %1: a circle square to the axis %2 -> %3 with its centre on it, fitted to %4 of %5 points from %6 (%7 px off on average) "
                                    "through %8's camera: at %9 along the axis from %2 (centre %10), radius %11 (%12 across)")
                         .arg(label, p3(*A), p3(*B))
                         .arg(c->used)
                         .arg(std::min<size_t>(im.pts.size(), 600))
                         .arg(im.from)
                         .arg(c->rms, 0, 'f', 2)
                         .arg(vp->title(), n0(c->h), p3(C), n0(r), n0(2 * r));
            if (c->rms > 2)
                lines << QStringLiteral("  (the points sit %1 px off it on average: the camera may not be the image's, or the outline read is another curve; check with op=overlay)").arg(c->rms, 0, 'f', 1);
            j["axis_circle"] = QJsonObject{{"height", c->h}, {"radius", r}, {"centre", QJsonArray{C.x, C.y, C.z}}, {"rms", c->rms}, {"used", c->used}};
            dn::SpaceEllipse s;
            s.centre = C, s.normal = axis, s.a = s.b = r;
            s.major.PerpendicularTo(axis);
            s.major.Unitize();
            s.minor = ON_CrossProduct(axis, s.major);
            j["space"] = QJsonArray{QJsonObject{{"centre", QJsonArray{C.x, C.y, C.z}}, {"a", r}, {"b", r}, {"normal", QJsonArray{axis.x, axis.y, axis.z}}}};
            placed.emplace_back(label, s);
            out.append(j);
            continue;
        }
        // Card 39H1: axis=[[x1, y1], [x2, y2]] (a line of the image, a revolved body's axis drawn there): the ellipse's
        // centre held on it, and its place along it given.
        std::optional<double> onAxis;
        if (o.contains(QStringLiteral("axis"))) {
            const QJsonArray a = o.value(QStringLiteral("axis")).toArray();
            const auto p0 = a.size() == 2 ? pointOf(a.at(0)) : std::nullopt, p1 = a.size() == 2 ? pointOf(a.at(1)) : std::nullopt;
            if (!p0 || !p1 || p0->DistanceTo(*p1) < 1)
                return refFail(label + QStringLiteral(": axis is a line of the image, [[x1, y1], [x2, y2]] (from the base toward the top): the ellipse's centre is held on it."));
            ON_2dVector d(p1->x - p0->x, p1->y - p0->y);
            d.Unitize();
            double along = 0, rms = 0;
            int used = 0;
            const bool sided = o.contains(QStringLiteral("side")) && o.value(QStringLiteral("side")).toString() != u"all";
            const auto e = dn::fitEllipseCentreOn(im.pts, *p0, d, &along, &rms, &used, sided ? 0.6 : 0.0);
            if (!e) return refFail(label + QStringLiteral(": no ellipse with its centre on that axis fits these points."));
            const double lineLen = p0->DistanceTo(*p1);
            const double offBefore = std::fabs((im.e.cx - p0->x) * -d.y + (im.e.cy - p0->y) * d.x);
            im.e = *e, im.rms = rms, im.used = used;
            if (im.inset > 0 && im.e.b > 4 * im.inset) im.e.a -= im.inset, im.e.b -= im.inset;
            onAxis = along;
            lines << QStringLiteral("- %1: its centre held on the axis [%2, %3] -> [%4, %5] px: %6 px along it from its first point (%7 of the way to the second)%8")
                         .arg(label)
                         .arg(p0->x, 0, 'f', 0).arg(p0->y, 0, 'f', 0).arg(p1->x, 0, 'f', 0).arg(p1->y, 0, 'f', 0)
                         .arg(along, 0, 'f', 1)
                         .arg(along / lineLen, 0, 'f', 3)
                         .arg(o.contains(QStringLiteral("units_per_px")) ? QStringLiteral(" = %1 %2").arg(n0(along * o.value(QStringLiteral("units_per_px")).toDouble()), unitsName(doc.units())) : QString());
            lines << QStringLiteral("  (a free fit put its centre %1 px off the axis; give centre_on= a model axis instead to read the height in model units through the camera)").arg(offBefore, 0, 'f', 1);
        }
        if (o.value(QStringLiteral("along_first")).toBool()) {
            // The first ellipse moved along its normal (a wheel's or a cylinder's other rim): only how far is fitted, to
            // this one's outline (a short arc is enough).
            if (placed.empty()) return refFail(label + QStringLiteral(": along_first needs an ellipse before it that was placed in space."));
            const dn::SpaceEllipse& first = placed.front().second;
            const dn::Projector project = vp->projector();
            const auto toImage = [&](const ON_3dPoint& X) { return fit.toImage(project(X)); };
            const auto sf = dn::fitShiftAlong(first, first.normal, im.pts, toImage, 3 * first.a, im.inset);
            QJsonObject j{{"label", label}};
            if (!sf) {
                lines << QStringLiteral("- %1: the first ellipse moved along its normal fits none of these %2 points: check side= / box=, or give points=.")
                             .arg(label)
                             .arg(im.pts.size());
                j["error"] = QStringLiteral("no shift fits");
            } else {
                dn::SpaceEllipse s = first;
                s.centre = first.centre + sf->offset * first.normal;
                lines << QStringLiteral("- %1: %2 moved %3 along its normal %4 (fitted to %5 of %6 points from %7, %8 px off on average): centre %9")
                             .arg(label, placed.front().first, n0(sf->offset), v3(first.normal))
                             .arg(sf->matched)
                             .arg(im.pts.size())
                             .arg(im.from)
                             .arg(sf->rms, 0, 'f', 2)
                             .arg(p3(s.centre));
                if (sf->matched < int(im.pts.size()) / 3)
                    lines << QStringLiteral("  (few points fit: the side given may show another curve; check with op=overlay)");
                j["shift"] = sf->offset;
                j["matched"] = sf->matched;
                j["space"] = QJsonArray{QJsonObject{{"centre", QJsonArray{s.centre.x, s.centre.y, s.centre.z}}, {"a", s.a}, {"b", s.b}}};
                placed.emplace_back(label, s);
            }
            out.append(j);
            continue;
        }
        lines << QStringLiteral("- %1: on the image (measured): centre [%2, %3] px, half axes %4 x %5 px, the long one at %6 deg (from +x, y down); fitted to "
                                "%7 of %8 points from %9, %10 px off on average")
                     .arg(label)
                     .arg(im.e.cx, 0, 'f', 1)
                     .arg(im.e.cy, 0, 'f', 1)
                     .arg(im.e.a, 0, 'f', 1)
                     .arg(im.e.b, 0, 'f', 1)
                     .arg(im.e.angle * 180 / M_PI, 0, 'f', 1)
                     .arg(im.used)
                     .arg(im.given)
                     .arg(im.from)
                     .arg(im.rms, 0, 'f', 2);
        if (im.used < im.given * 0.6)
            lines << QStringLiteral("  (only %1% of the outline is on one ellipse: check the fit with op=overlay, or give box= / side= / points=)")
                         .arg(int(std::lround(100.0 * im.used / std::max(1, im.given))));
        // Card 39K-bug: a fit to part of an outline (half a rim, its back hidden) can put the centre far off and the long
        // axis wider than the thing: said, with what to use instead.
        QString unsure;
        if (!im.pts.empty() && im.e.a > 0 && im.e.b > 0) {
            double l = 1e300, t = 1e300, r = -1e300, btm = -1e300;
            for (const ON_2dPoint& p : im.pts) l = std::min(l, p.x), r = std::max(r, p.x), t = std::min(t, p.y), btm = std::max(btm, p.y);
            const double span = std::max(r - l, btm - t);
            const double ca = std::cos(im.e.angle), sa = std::sin(im.e.angle);
            std::vector<double> angles;
            for (const ON_2dPoint& p : im.pts) {
                const double dx = p.x - im.e.cx, dy = p.y - im.e.cy;
                const double u = (dx * ca + dy * sa) / im.e.a, v = (-dx * sa + dy * ca) / im.e.b;
                if (std::fabs(std::hypot(u, v) - 1) < 0.15) angles.push_back(std::atan2(v, u));
            }
            double seen = 0;
            if (angles.size() >= 3) {
                std::sort(angles.begin(), angles.end());
                double gap = angles.front() + 2 * M_PI - angles.back();
                for (size_t i = 1; i < angles.size(); ++i) gap = std::max(gap, angles[i] - angles[i - 1]);
                seen = (2 * M_PI - gap) * 180 / M_PI;
            }
            const bool outside = !onAxis && (im.e.cx < l - 0.25 * span || im.e.cx > r + 0.25 * span || im.e.cy < t - 0.25 * span || im.e.cy > btm + 0.25 * span);
            QStringList what;
            if (seen < 200) what << QStringLiteral("only about %1 deg of it was seen (part of an outline: half a rim, its back hidden)").arg(seen, 0, 'f', 0);
            if (2 * im.e.a > 1.3 * span) what << QStringLiteral("its long axis (%1 px) is wider than the outline read (%2 px)").arg(2 * im.e.a, 0, 'f', 0).arg(span, 0, 'f', 0);
            if (outside) what << QStringLiteral("its centre lies well outside the points");
            if (!what.isEmpty() && (seen < 200 ? (2 * im.e.a > 1.3 * span || outside || seen < 120) : true)) {
                unsure = what.join(QStringLiteral("; "));
                lines << QStringLiteral("  warning: this ellipse is not to be trusted: %1. Part of an outline does not fix an ellipse: read the widths "
                                        "with op=widths along the axis instead, or try a guess with plan dry_run overlay=; axis= (the axis drawn on the "
                                        "image) or centre_on= (a model axis) holds the centre where it must be.")
                             .arg(unsure);
            }
        }
        QJsonObject j{{"label", label},
                      {"image", QJsonObject{{"centre", QJsonArray{im.e.cx, im.e.cy}}, {"a", im.e.a}, {"b", im.e.b}, {"angle", im.e.angle * 180 / M_PI},
                                            {"rms", im.rms}, {"used", im.used}, {"given", im.given}}}};
        if (onAxis) j["axis_along_px"] = *onAxis;  // card 39H1
        if (!unsure.isEmpty()) j["warning"] = unsure;  // card 39K-bug
        auto sp = ellipseInSpace(vp, im.e, ray, o);
        if (auto* bad = std::get_if<QString>(&sp)) {
            lines << QStringLiteral("  in space: ") + *bad;
            j["error"] = *bad;
        } else {
            const SpaceAnswer& a = std::get<SpaceAnswer>(sp);
            lines << a.lines;
            j["space"] = a.json;
            if (!a.found.empty()) placed.emplace_back(label, a.found.front());
        }
        out.append(j);
    }
    QJsonObject numbers{{"ellipses", out}};
    if (placed.size() >= 2) {
        const auto& [la, a] = placed[0];
        const auto& [lb, b] = placed[1];
        const ON_3dVector d = b.centre - a.centre;
        const double along = std::fabs(d * a.normal);
        lines << QStringLiteral("between %1 and %2: the centres are %3 apart, %4 along %1's normal (a thickness: a wheel's, a disc's, a cylinder's "
                                "length), %5 across it")
                     .arg(la, lb, n0(d.Length()), n0(along), n0(std::sqrt(std::max(0.0, d.LengthSquared() - along * along))));
        const ON_3dPoint eye = vp->cameraLocation();
        if (vp->view() == ViewportWidget::View::Perspective)
            lines << QStringLiteral("  %1 is the nearer the camera (the rim whose whole face you see is the near one; if that is not what you fitted, swap the sides). "
                                    "A large distance across the normal: one fit took the wrong curve (check with op=overlay, or give points=).")
                         .arg(eye.DistanceTo(a.centre) < eye.DistanceTo(b.centre) ? la : lb);
        numbers["between"] = QJsonObject{{"distance", d.Length()}, {"along_normal", along}};
    }
    return {{"ok", true}, {"text", lines.join(QLatin1Char('\n'))}, {"numbers", numbers}};
}

// reference_image op=guess: sizes the image hides, from common proportions (each said to be a guess).
QJsonObject guessHidden(const dn::Document& doc, const QJsonObject& req)
{
    const double toMm = ON::UnitScale(doc.units(), ON::LengthUnitSystem::Millimeters);
    const QString u = unitsName(doc.units());
    std::vector<std::string> asked;
    const QJsonValue askV = req.value(QStringLiteral("sizes"));
    for (const auto& v : askV.isArray() ? askV.toArray() : QJsonArray{askV})
        if (!v.toString().trimmed().isEmpty()) asked.push_back(v.toString().trimmed().toLower().toStdString());
    if (asked.empty()) {
        QStringList names;
        for (const auto& [n, what] : dn::hiddenSizeNames()) names << QStringLiteral("%1 (%2)").arg(QString::fromStdString(n), QString::fromStdString(what));
        return refFail(QStringLiteral("op=guess needs sizes=[...], the sizes the image hides: %1. known={...} gives the ones you read (model units; "
                                      "roof_pitch in degrees, storeys a count).")
                           .arg(names.join(QStringLiteral(", "))));
    }
    std::map<std::string, double> known;
    const QJsonObject k = req.value(QStringLiteral("known")).toObject();
    for (auto it = k.begin(); it != k.end(); ++it) {
        const std::string key = it.key().trimmed().toLower().toStdString();
        const bool plain = key == "roof_pitch" || key == "storeys";
        known[key] = it.value().toDouble() * (plain ? 1.0 : toMm);
    }
    QStringList lines;
    QJsonArray out;
    for (const dn::HiddenSize& h : dn::guessHiddenSizes(asked, known)) {
        const double f = h.angle ? 1.0 : 1.0 / toMm;
        const QString unit = h.angle ? QStringLiteral("deg") : u;
        QJsonObject o{{"name", QString::fromStdString(h.name)}, {"guess", h.guess}};
        if (h.value == 0 && h.low == 0) {
            lines << QStringLiteral("- %1: %2").arg(QString::fromStdString(h.name), QString::fromStdString(h.how));
            o["error"] = QString::fromStdString(h.how);
            out.append(o);
            continue;
        }
        o["value"] = h.value * f;
        o["range"] = QJsonArray{h.low * f, h.high * f};
        QString line = QStringLiteral("- %1: %2 %3").arg(QString::fromStdString(h.name), n0(h.value * f), unit);
        if (h.guess) line += QStringLiteral("  GUESS (usual %1-%2): %3").arg(n0(h.low * f), n0(h.high * f), QString::fromStdString(h.how));
        else line += QStringLiteral("  (%1: not a guess)").arg(QString::fromStdString(h.how));
        if (h.guess && !h.check.empty()) line += QStringLiteral("; check: ") + QString::fromStdString(h.check);
        lines << line;
        out.append(o);
    }
    lines << QStringLiteral("A GUESS is a common proportion, not read from the image: say so in the plan (its what), and measure it as soon as any "
                            "view shows it (reference_image op=measure).");
    return {{"ok", true}, {"text", lines.join(QLatin1Char('\n'))}, {"numbers", QJsonObject{{"sizes", out}}}};
}

// view_proportions sections=: the image's silhouette width against the model's at heights (or along another axis),
// in model units. Lines go to `lines`; nothing or an error.
std::optional<QString> sectionWidths(const dn::Document& doc, ViewportWidget* vp, const QJsonObject& req, const std::vector<dn::ObjectId>& ids,
                                     const std::optional<dn::PixelBox>& imageWhole, QStringList& lines, QJsonArray& numbers,
                                     QJsonObject* depthOut = nullptr)
{
    const QJsonArray list = req.value(QStringLiteral("sections")).toArray();
    if (list.isEmpty()) return QStringLiteral("sections is a list of heights ([20000, 40000]) or of {\"at\": 40000, \"image\": [x1, x2]}.");
    // The axis the sections are across: z (heights) unless axis says x, y or [dx, dy, dz].
    ON_3dVector axis(0, 0, 1);
    QString axisName = QStringLiteral("z");
    const QJsonValue av = req.value(QStringLiteral("axis"));
    if (av.isString()) {
        axisName = av.toString().trimmed().toLower();
        if (axisName == u"x") axis = ON_3dVector(1, 0, 0);
        else if (axisName == u"y") axis = ON_3dVector(0, 1, 0);
        else if (axisName != u"z") return QStringLiteral("axis is x, y, z or [dx, dy, dz].");
    } else if (av.isArray() && av.toArray().size() == 3) {
        axis = ON_3dVector(av.toArray().at(0).toDouble(), av.toArray().at(1).toDouble(), av.toArray().at(2).toDouble());
        if (!axis.Unitize()) return QStringLiteral("axis has no length.");
        axisName = QStringLiteral("t");
    }
    ON_BoundingBox box;
    for (dn::ObjectId id : ids)
        if (const dn::Object* o = doc.find(id)) {
            const ON_BoundingBox b = dn::objectBox(doc, *o);
            if (b.IsValid()) box.Union(b);
        }
    if (!box.IsValid()) return QStringLiteral("sections: the parts have no size.");
    const ON_3dPoint centre = box.Center();
    const double diag = std::max(box.Diagonal().Length(), 1e-9);
    const QString u = unitsName(doc.units());
    const dn::Projector project = vp->projector();

    // The image, when there is one (path, or the view's background image).
    std::optional<RefImage> ref;
    std::optional<dn::RgbImage> img;
    dn::ImageBackground bg;
    {
        QString why;
        if (!req.value(QStringLiteral("path")).toString().isEmpty() || vp->viewBitmap()) {
            ref = refImageOf(req, vp, &why);
            if (!ref) return why;
            img = rgbOf(ref->image);
            bg = dn::imageBackground(*img);
        }
    }
    const dn::ImageFit fit = ref ? dn::ImageFit::of(ref->width, ref->height, vp->width(), vp->height()) : dn::ImageFit{};
    std::optional<dn::ObjectMask> object;  // card 39G1
    // Where the image is read: inside the whole's box given (image=), else inside the model's box in the view grown by a
    // quarter (labels, the axis icon and far grid lines left out).
    std::optional<dn::PixelBox> clip = imageWhole;
    if (!clip && ref) {
        ON_3dPoint corners[8];
        box.GetCorners(corners);
        double l = 1e300, t = 1e300, r = -1e300, b = -1e300;
        for (const ON_3dPoint& c : corners) {
            const ON_2dPoint q = fit.toImage(project(c));
            if (!std::isfinite(q.x) || !std::isfinite(q.y)) continue;
            l = std::min(l, q.x), r = std::max(r, q.x), t = std::min(t, q.y), b = std::max(b, q.y);
        }
        if (r > l && b > t) {
            const double gx = (r - l) / 4, gy = (b - t) / 4;
            clip = dn::PixelBox{l - gx, t - gy, r + gx, b + gy};
        }
    }
    if (ref)
        lines << QStringLiteral("sections across the view (the image read where it differs from its backdrop, #%1 and the other colours round its border, "
                                "thin lines and seams not taken for its outline, inside [%2, %3] to [%4, %5] px of the image%6):")
                     .arg(bg.colour, 6, 16, QLatin1Char('0'))
                     .arg(clip ? clip->left : 0, 0, 'f', 0)
                     .arg(clip ? clip->top : 0, 0, 'f', 0)
                     .arg(clip ? clip->right : ref->width, 0, 'f', 0)
                     .arg(clip ? clip->bottom : ref->height, 0, 'f', 0)
                     .arg(imageWhole ? QStringLiteral(", the whole's box given") : QStringLiteral(", the model's box grown by a quarter"));
    else
        lines << QStringLiteral("sections across the view (no reference image: path= or a placed image compares them; the model only):");

    for (qsizetype i = 0; i < list.size(); ++i) {
        const QJsonValue e = list.at(i);
        double at = 0;
        QJsonObject spec;
        if (e.isDouble()) {
            at = e.toDouble();
        } else if (e.isObject()) {
            spec = e.toObject();
            const QJsonValue v = spec.contains(QStringLiteral("at")) ? spec.value(QStringLiteral("at")) : spec.value(axisName);
            if (!v.isDouble()) return QStringLiteral("sections: entry %1 has no \"at\" (the %2 value).").arg(i + 1).arg(axisName);
            at = v.toDouble();
        } else {
            return QStringLiteral("sections: entry %1 is a number or {\"at\": ..., \"image\": [x1, x2]}.").arg(i + 1);
        }
        const QString name = axisName == u"t" ? QStringLiteral("t=%1").arg(n0(at)) : QStringLiteral("%1=%2").arg(axisName, n0(at));
        // The point on the parts' middle line at that value; the line across the view through it.
        const ON_3dPoint P = centre + (at - ON_3dVector(centre) * axis) * axis;
        const ON_2dPoint p = project(P), q = project(P + 0.01 * diag * axis);
        if (!std::isfinite(p.x) || !std::isfinite(q.x)) {
            lines << QStringLiteral("- %1: behind the camera").arg(name);
            continue;
        }
        ON_2dVector d(q.x - p.x, q.y - p.y);
        if (!d.Unitize()) {
            lines << QStringLiteral("- %1: the view looks along the axis (a section is not seen across)").arg(name);
            continue;
        }
        ON_2dVector n(-d.y, d.x);
        if (n.x < -1e-9 || (std::fabs(n.x) <= 1e-9 && n.y < 0)) n = -n;
        const bool horizontal = std::fabs(n.x) >= std::fabs(n.y);
        const QString lo = horizontal ? QStringLiteral("left") : QStringLiteral("top"), hi = horizontal ? QStringLiteral("right") : QStringLiteral("bottom");
        const double L = std::hypot(vp->width(), vp->height());
        const ON_2dPoint A(p.x - n.x * L, p.y - n.y * L), B(p.x + n.x * L, p.y + n.y * L);
        const double upp = unitsPerViewPixel(vp, P, p, n);
        QJsonObject o{{"at", at}, {"axis", axisName}, {"units_per_px", upp}};
        // The model's silhouette on that line (view pixels from p).
        const auto spans = dn::silhouetteSpans(doc, project, ids, A, B);
        std::optional<std::pair<double, double>> model;
        if (!spans.empty()) model = std::make_pair(spans.front().from - L, spans.back().to - L);
        // The image's: the edges given, else read from the pixels.
        std::optional<std::pair<double, double>> image;
        int imageRuns = 0;
        if (ref) {
            const QJsonArray given = spec.value(QStringLiteral("image")).toArray();
            const ON_2dPoint pi = fit.toImage(p);
            if (given.size() == 2 && given.at(0).isDouble()) {
                // [x1, x2] on the image's row through the section (or along the line, by its x).
                auto alongOf = [&](double x) {
                    const ON_2dPoint v = fit.toView(ON_2dPoint(x, pi.y));
                    return (v.x - p.x) * n.x + (v.y - p.y) * n.y;
                };
                image = std::make_pair(std::min(alongOf(given.at(0).toDouble()), alongOf(given.at(1).toDouble())),
                                       std::max(alongOf(given.at(0).toDouble()), alongOf(given.at(1).toDouble())));
            } else if (given.size() == 2) {
                const auto g0 = pointOf(given.at(0)), g1 = pointOf(given.at(1));
                if (!g0 || !g1) return QStringLiteral("sections: image is [x1, x2] (on the section's row) or [[x1, y1], [x2, y2]], pixels of the image.");
                auto alongOf = [&](const ON_2dPoint& g) {
                    const ON_2dPoint v = fit.toView(g);
                    return (v.x - p.x) * n.x + (v.y - p.y) * n.y;
                };
                image = std::make_pair(std::min(alongOf(*g0), alongOf(*g1)), std::max(alongOf(*g0), alongOf(*g1)));
            } else {
                const ON_2dPoint Ai = fit.toImage(A), Bi = fit.toImage(B);
                // Card 39G1: the object's mask (every backdrop colour, thin lines left out, seams inside it filled), so a
                // lit surface close to the backdrop is not cut off at its seam lines.
                if (!object) object = dn::objectMask(*img, clip);
                const auto runs = dn::mergeSpans(dn::maskSpans(*object, Ai, Bi, 2.5), 3.0);
                imageRuns = int(runs.size());
                // Image pixels from Ai to view pixels from p.
                if (!runs.empty()) image = std::make_pair(runs.front().from * fit.scale - L, runs.back().to * fit.scale - L);
                o["image_row_px"] = pi.y;
            }
        }
        QString line = QStringLiteral("- %1").arg(name);
        if (!(upp > 0)) {
            lines << line + QStringLiteral(": no scale at that point (behind the camera?)");
            continue;
        }
        auto len = [&](const std::pair<double, double>& s) { return (s.second - s.first) * upp; };
        if (image) {
            o["image"] = len(*image);
            line += QStringLiteral(": image %1 wide").arg(n0(len(*image)));
            if (imageRuns > 1) line += QStringLiteral(" (%1 pieces, outer edges)").arg(imageRuns);
        } else if (ref) {
            line += QStringLiteral(": the image shows nothing on this line");
        }
        if (model) {
            o["model"] = len(*model);
            line += QStringLiteral("%1model %2").arg(image || ref ? QStringLiteral(", ") : QStringLiteral(": ")).arg(n0(len(*model)));
            if (spans.size() > 1) line += QStringLiteral(" (%1 pieces)").arg(spans.size());
        } else {
            line += QStringLiteral("%1the model shows nothing on this line").arg(image || ref ? QStringLiteral(", ") : QStringLiteral(": "));
        }
        if (image && model) {
            const double diff = len(*model) - len(*image);
            const double rel = len(*image) > 0 ? diff / len(*image) : 0;
            o["diff"] = diff;
            o["off"] = rel;
            const double dl = (model->first - image->first) * upp, dr = (model->second - image->second) * upp;
            o["edges"] = QJsonArray{dl, dr};
            if (std::fabs(rel) < 0.02) line += QStringLiteral(": within 2%");
            else line += QStringLiteral(": the model is %1 %2 (%3%4%)").arg(n0(std::fabs(diff)), diff < 0 ? QStringLiteral("narrower") : QStringLiteral("wider"),
                                                                                diff < 0 ? QStringLiteral("-") : QStringLiteral("+")).arg(std::fabs(rel) * 100, 0, 'f', 1);
            auto edge = [&](const QString& side, double dv, bool low) {
                if (std::fabs(dv) < 0.01 * len(*image)) return QStringLiteral("%1 edge matches").arg(side);
                const bool out = low ? dv < 0 : dv > 0;
                return QStringLiteral("%1 edge %2 %3").arg(side, n0(std::fabs(dv)), out ? QStringLiteral("outside the image's") : QStringLiteral("inside"));
            };
            line += QStringLiteral("; %1, %2").arg(edge(lo, dl, true), edge(hi, dr, false));
        }
        line += QStringLiteral(" [1 px = %1 here]").arg(upp, 0, 'g', 3);
        lines << line;
        // The model's own cut there: its size across the view and in depth (a cut deeper than wide: an ellipse, or turned).
        const ON_Plane cut(P, axis);
        const auto pts = dn::sectionPoints(doc, ids, cut);
        const ON_Line r0 = vp->viewRay(QPointF(p.x, p.y)), r1 = vp->viewRay(QPointF(p.x + n.x, p.y + n.y));
        ON_3dVector look = r0.Direction();
        look.Unitize();
        const auto h0 = hit(r0, ON_Plane(P, look)), h1 = hit(r1, ON_Plane(P, look));
        ON_3dVector across = h0 && h1 ? *h1 - *h0 : ON_3dVector(1, 0, 0);
        across = across - (across * axis) * axis;
        ON_3dVector deep = ON_CrossProduct(axis, across);
        const bool axesOk = across.Unitize() && deep.Unitize();
        std::optional<std::pair<double, double>> modelCut;
        if (!pts.empty() && axesOk) {
            {
                double a0 = 1e300, a1 = -1e300, d0 = 1e300, d1 = -1e300;
                ON_BoundingBox cb;
                for (const ON_3dPoint& c : pts) {
                    const ON_3dVector v = c - P;
                    a0 = std::min(a0, v * across), a1 = std::max(a1, v * across);
                    d0 = std::min(d0, v * deep), d1 = std::max(d1, v * deep);
                    cb.Set(c, cb.IsValid());
                }
                o["cut"] = QJsonArray{a1 - a0, d1 - d0};
                modelCut = std::make_pair(a1 - a0, d1 - d0);
                QString c = QStringLiteral("  the model's cut at %1: %2 across the view x %3 deep").arg(name, n0(a1 - a0), n0(d1 - d0));
                if (axisName == u"z") c += QStringLiteral(" (x %1..%2, y %3..%4)").arg(n0(cb.m_min.x), n0(cb.m_max.x), n0(cb.m_min.y), n0(cb.m_max.y));
                lines << c;
            }
        }
        // Card 39F: the image's section in depth too, from the ellipse its outline makes at that height (a top or bottom
        // face, a rim): {"at": h, "ellipse": "auto"} (or depth=true for every entry) fits the silhouette's upper outline
        // when the camera looks down on that plane (lower when up), or {"ellipse": {"points": [...]}} / {"box", "side"}.
        const QJsonValue ev = spec.contains(QStringLiteral("ellipse")) ? spec.value(QStringLiteral("ellipse"))
                              : req.value(QStringLiteral("depth")).toBool() ? QJsonValue(QStringLiteral("auto"))
                                                                             : QJsonValue();
        if (!ev.isUndefined() && !ev.isNull() && axesOk && ref) {
            const bool down = (vp->cameraLocation() - P) * axis > 0;
            QJsonObject eo = ev.isObject() ? ev.toObject() : QJsonObject{};
            std::optional<dn::PixelBox> ebox = clip;
            if (!ev.isObject()) {
                // The far half of the face: above the section's middle (looking down) or below it (looking up).
                const ON_2dPoint pi = fit.toImage(p);
                // Near the model's own cut there (half as wide again round it: the image's may differ), so that the
                // view's label or a far part is not taken for it.
                if (!pts.empty()) {
                    double l = 1e300, t = 1e300, r = -1e300, b = -1e300;
                    for (const ON_3dPoint& c : pts) {
                        const ON_2dPoint q = fit.toImage(project(c));
                        if (!std::isfinite(q.x) || !std::isfinite(q.y)) continue;
                        l = std::min(l, q.x), r = std::max(r, q.x), t = std::min(t, q.y), b = std::max(b, q.y);
                    }
                    if (r > l) {
                        const double gx = (r - l) / 4, gy = std::max(b - t, (r - l) / 4);
                        const dn::PixelBox near{l - gx, t - gy, r + gx, b + gy};
                        ebox = ebox ? dn::PixelBox{std::max(ebox->left, near.left), std::max(ebox->top, near.top), std::min(ebox->right, near.right),
                                                   std::min(ebox->bottom, near.bottom)}
                                    : near;
                    }
                }
                if (ebox) {
                    if (down) ebox->bottom = std::min(ebox->bottom, pi.y);
                    else ebox->top = std::max(ebox->top, pi.y);
                }
            }
            auto ie = imageEllipseOf(eo, &*ref, &*img, &bg, ebox, down ? dn::OutlineSide::Top : dn::OutlineSide::Bottom);
            if (auto* bad = std::get_if<QString>(&ie)) {
                lines << QStringLiteral("  the image's section at %1 in depth: %2").arg(name, *bad);
            } else {
                const ImageEllipse& im = std::get<ImageEllipse>(ie);
                const dn::PixelRay ray = [vp, fit](const ON_2dPoint& q) {
                    const ON_2dPoint v = fit.toView(q);
                    return vp->viewRay(QPointF(v.x, v.y));
                };
                const auto s = dn::ellipseOnPlane(im.e, ray, cut);
                if (!s) {
                    lines << QStringLiteral("  the image's section at %1 in depth: the plane is seen edge on (no depth to read)").arg(name);
                } else {
                    const double ia = 2 * s->halfExtent(across), id = 2 * s->halfExtent(deep);
                    QString c = QStringLiteral("  the image's section at %1, from the ellipse of its outline (%2 of %3 points, %4 px off): %5 across x %6 deep "
                                               "(%7)")
                                    .arg(name)
                                    .arg(im.used)
                                    .arg(im.given)
                                    .arg(im.rms, 0, 'f', 2)
                                    .arg(n0(ia), n0(id))
                                    .arg(id < 0.9 * ia ? QStringLiteral("flat: shallower than wide") : id > 1.1 * ia ? QStringLiteral("deeper than wide")
                                                                                                         : QStringLiteral("about round"));
                    o["image_cut"] = QJsonArray{ia, id};
                    if (modelCut) {
                        const double dd = modelCut->second - id, da = modelCut->first - ia;
                        c += QStringLiteral("; the model's %1 x %2: ").arg(n0(modelCut->first), n0(modelCut->second));
                        if (std::fabs(dd) < 0.03 * std::max(id, 1e-9)) c += QStringLiteral("the depth matches (within 3%)");
                        else c += QStringLiteral("the model is %1 %2 in depth (%3%4%)").arg(n0(std::fabs(dd)), dd > 0 ? QStringLiteral("deeper") : QStringLiteral("shallower"),
                                                                                           dd > 0 ? QStringLiteral("+") : QStringLiteral("-")).arg(std::fabs(dd) / std::max(id, 1e-9) * 100, 0, 'f', 1);
                        if (std::fabs(da) >= 0.03 * std::max(ia, 1e-9))
                            c += QStringLiteral(", %1 %2 across").arg(n0(std::fabs(da)), da > 0 ? QStringLiteral("wider") : QStringLiteral("narrower"));
                        o["depth_diff"] = dd;
                    }
                    lines << c;
                    lines << QStringLiteral("    (read only where the image shows the section's own outline at that height: a top or bottom face, a rim; "
                                            "check the fit with reference_image op=overlay)");
                }
            }
        }
        numbers.append(o);
    }
    lines << QStringLiteral("A width at one height cannot tell a circle from an ellipse or a turned section: compare in a second view (Front and "
                            "Right, or the image's view and one turned 90 deg) or where the image shows the section's own outline.");
    // Card 39J1: the image's depth not read here (no ellipse asked): said plainly, with the clues.
    bool depthAsked = req.value(QStringLiteral("depth")).toBool();
    for (const auto& e : list) depthAsked = depthAsked || e.toObject().contains(QStringLiteral("ellipse"));
    if (ref && depthOut && !depthAsked) lines << depthNote(vp, {}, *depthOut);
    return std::nullopt;
}

// Card 39G1: view_proportions outline=true: how well the model's silhouette matches the image's, both as 2D outlines
// under the view's camera (a number to compare guesses by, instead of judging an overlay by eye).
std::optional<QString> outlineMatch(const dn::Document& doc, ViewportWidget* vp, const QJsonObject& req, const std::vector<dn::ObjectId>& ids,
                                    const std::optional<dn::PixelBox>& imageWhole, QStringList& lines, QJsonObject& numbers)
{
    if (req.value(QStringLiteral("path")).toString().trimmed().isEmpty() && !vp->viewBitmap())
        return QStringLiteral("outline=true compares the model with the reference image: give path= (the image file) or place it in %1 first "
                              "(reference_image op=place).").arg(vp->title());
    QString why;
    const auto ref = refImageOf(req, vp, &why);
    if (!ref) return why;
    if (ref->image.isNull()) return QStringLiteral("outline=true reads the image's pixels: give path= (the image file).");
    const dn::RgbImage img = rgbOf(ref->image);
    const int W = img.width, H = img.height;
    const dn::ImageFit fit = dn::ImageFit::of(ref->width, ref->height, vp->width(), vp->height());
    const dn::Projector project = vp->projector();
    const auto model = dn::silhouetteMask(doc, [&](const ON_3dPoint& p) {
        const ON_2dPoint q = project(p);
        return std::isfinite(q.x) && std::isfinite(q.y) ? fit.toImage(q) : q;
    }, ids, W, H);
    // Where the image is read: image.whole's box, else round the model's silhouette grown by half its size each way.
    int l = W, t = H, r = -1, b = -1;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            if (model[size_t(y) * size_t(W) + size_t(x)]) l = std::min(l, x), r = std::max(r, x), t = std::min(t, y), b = std::max(b, y);
    if (r < 0) {
        lines << QStringLiteral("outline: the model is not seen on the image from %1's camera (match the view to the image first: set_camera; "
                                "reference_image op=camera).").arg(vp->title());
        return std::nullopt;
    }
    std::optional<dn::PixelBox> clip = imageWhole;
    if (!clip) {
        const double gx = (r - l + 1) / 2.0, gy = (b - t + 1) / 2.0;
        clip = dn::PixelBox{l - gx, t - gy, r + 1 + gx, b + 1 + gy};
    }
    const dn::ObjectMask object = dn::objectMask(img, clip);
    if (object.empty()) {
        lines << QStringLiteral("outline: the image shows nothing apart from its backdrop near the model (give image={\"whole\": [[x1, y1], [x2, y2]]} round the object).");
        return std::nullopt;
    }
    const dn::OutlineMatch m = dn::compareOutlines(model, object.mask, W, H);
    if (!m.ok) return QStringLiteral("outline: nothing to compare.");
    // Model units per image pixel at the model's middle, on the plane there facing the camera.
    ON_BoundingBox box;
    for (dn::ObjectId id : ids)
        if (const dn::Object* o = doc.find(id)) {
            const ON_BoundingBox bb = dn::objectBox(doc, *o);
            if (bb.IsValid()) box.Union(bb);
        }
    const ON_3dPoint centre = box.IsValid() ? box.Center() : ON_3dPoint::Origin;
    const ON_2dPoint pc = project(centre);
    const double upp = std::isfinite(pc.x) ? unitsPerViewPixel(vp, centre, pc, ON_2dVector(1, 0)) * fit.scale : 0;
    // Where the largest deviation is, in words: in the image's silhouette's box, thirds across and down.
    const dn::PixelBox& ib = object.box;
    const double fx = (m.worstAt.x - ib.left) / std::max(1.0, ib.right - ib.left), fy = (m.worstAt.y - ib.top) / std::max(1.0, ib.bottom - ib.top);
    const QString vert = fy < 1.0 / 3 ? QStringLiteral("top") : fy < 2.0 / 3 ? QStringLiteral("middle") : QStringLiteral("bottom");
    const QString horiz = fx < 1.0 / 3 ? QStringLiteral("left") : fx < 2.0 / 3 ? QStringLiteral("centre") : QStringLiteral("right");
    QJsonObject o{{"iou", m.iou}, {"only_image", m.onlyImage}, {"only_model", m.onlyModel}, {"mean_off_px", m.meanOff}, {"worst_px", m.worst},
                  {"worst_at", QJsonArray{m.worstAt.x, m.worstAt.y}},
                  {"worst", m.worstImageBeyond ? QStringLiteral("image beyond the model") : QStringLiteral("model beyond the image")},
                  {"image_box_px", QJsonArray{ib.left, ib.top, ib.right, ib.bottom}}, {"camera", vp->title()},
                  {"model_box_px", QJsonArray{l, t, r + 1, b + 1}}};  // card 39J1
    QString at = QStringLiteral("at [%1, %2] px of the image (the %3 %4 of the image's outline, %5% down it)")
                     .arg(m.worstAt.x, 0, 'f', 0)
                     .arg(m.worstAt.y, 0, 'f', 0)
                     .arg(vert, horiz)
                     .arg(int(std::lround(std::clamp(fy, 0.0, 1.0) * 100)));
    QString size = QStringLiteral("%1 px").arg(m.worst, 0, 'f', 1);
    if (upp > 0) {
        size += QStringLiteral(" (about %1 %2 at the model's depth)").arg(n0(m.worst * upp), unitsName(doc.units()));
        o["worst_units"] = m.worst * upp;
        o["units_per_px"] = upp;
        ON_3dVector look = vp->viewRay(QPointF(pc.x, pc.y)).Direction();
        if (look.Unitize()) {
            const ON_2dPoint v = fit.toView(m.worstAt);
            if (const auto w = hit(vp->viewRay(QPointF(v.x, v.y)), ON_Plane(centre, look))) {
                at += QStringLiteral(", near [%1, %2, %3] in the model").arg(n0(w->x), n0(w->y), n0(w->z));
                o["worst_model"] = QJsonArray{w->x, w->y, w->z};
            }
        }
    }
    lines << QStringLiteral("outline (the model's silhouette against the image's, as 2D outlines under %1's camera: a 2D comparison, not 3D; "
                            "it means something only when the view's camera is the image's):").arg(vp->title());
    lines << QStringLiteral("- overlap %1 (intersection over union: 1 the same outline); the image alone covers %2% of the union, the model "
                            "alone %3%; the outlines are %4 px apart on average")
                 .arg(m.iou, 0, 'f', 3)
                 .arg(m.onlyImage * 100, 0, 'f', 1)
                 .arg(m.onlyModel * 100, 0, 'f', 1)
                 .arg(m.meanOff, 0, 'f', 1);
    lines << QStringLiteral("- largest deviation %1 %2: %3 there")
                 .arg(size, at, m.worstImageBeyond ? QStringLiteral("the image reaches beyond the model") : QStringLiteral("the model reaches beyond the image"));
    if (object.pixels > 0 && object.nearBackdrop > 0.1 * object.pixels)
        lines << QStringLiteral("  (%1% of the image's object is close to the backdrop's colour: its outline there is less sure; check with "
                                "reference_image op=overlay)").arg(int(std::lround(100.0 * object.nearBackdrop / object.pixels)));
    // Card 39H1: where they differ, piece by piece (the largest first, at most 5): each piece's box on the image, its
    // size in model units, how far it reaches beyond the other outline, and the model's part nearest it, on which side.
    {
        const auto regions = dn::mismatchRegions(model, object.mask, W, H, 5);
        // Each part's own silhouette and the distance to it (at most 40 parts: the largest objects are what is compared).
        struct PartMask {
            dn::ObjectId id;
            std::vector<float> dist;
            dn::PixelBox box{1e300, 1e300, -1e300, -1e300};
            ON_3dPoint centre;
        };
        std::vector<PartMask> parts;
        if (!regions.empty()) {
            const auto toPixel = [&](const ON_3dPoint& p) {
                const ON_2dPoint q = project(p);
                return std::isfinite(q.x) && std::isfinite(q.y) ? fit.toImage(q) : q;
            };
            for (dn::ObjectId id : ids) {
                if (parts.size() >= 40) break;
                const dn::Object* ob = doc.find(id);
                if (!ob) continue;
                const auto pm = dn::silhouetteMask(doc, toPixel, {id}, W, H);
                PartMask p{id, dn::distanceToMask(pm, W, H)};
                bool any = false;
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x)
                        if (pm[size_t(y) * size_t(W) + size_t(x)])
                            any = true, p.box.left = std::min(p.box.left, double(x)), p.box.right = std::max(p.box.right, x + 1.0),
                            p.box.top = std::min(p.box.top, double(y)), p.box.bottom = std::max(p.box.bottom, y + 1.0);
                if (!any) continue;
                const ON_BoundingBox bb = dn::objectBox(doc, *ob);
                p.centre = bb.IsValid() ? bb.Center() : centre;
                parts.push_back(std::move(p));
            }
        }
        auto partName = [&](dn::ObjectId id) {
            const dn::Object* ob = doc.find(id);
            return ob && !ob->name.empty() ? QStringLiteral("'%1' (#%2)").arg(QString::fromStdString(ob->name)).arg(id) : QStringLiteral("#%1").arg(id);
        };
        // A direction on the image at a part's depth, as the model's axis it is nearest (+x side ...).
        auto sideOf3d = [&](const ON_3dPoint& at3, const ON_2dPoint& from, const ON_2dPoint& to) -> QString {
            ON_3dVector look = vp->viewRay(vp->worldToScreen(at3)).Direction();
            if (!look.Unitize()) return {};
            const ON_Plane facing(at3, look);
            const ON_2dPoint vf = fit.toView(from), vt = fit.toView(to);
            const auto a = hit(vp->viewRay(QPointF(vf.x, vf.y)), facing), b = hit(vp->viewRay(QPointF(vt.x, vt.y)), facing);
            if (!a || !b) return {};
            const ON_3dVector d = *b - *a;
            const double ax = std::fabs(d.x), ay = std::fabs(d.y), az = std::fabs(d.z);
            if (ax >= ay && ax >= az) return d.x > 0 ? QStringLiteral("+x") : QStringLiteral("-x");
            if (ay >= az) return d.y > 0 ? QStringLiteral("+y") : QStringLiteral("-y");
            return d.z > 0 ? QStringLiteral("+z (above)") : QStringLiteral("-z (below)");
        };
        QJsonArray rj;
        if (regions.empty()) {
            lines << QStringLiteral("- no piece differs by more than 2.5 px: the outlines agree up to their drawn lines.");
        } else {
            lines << QStringLiteral("- where they differ (pieces reaching 2.5 px or more beyond the other outline, the largest first):");
        }
        int k = 0;
        for (const dn::MismatchRegion& r : regions) {
            ++k;
            const double bw = r.box.right - r.box.left, bh = r.box.bottom - r.box.top;
            QJsonObject ro{{"kind", r.imageOnly ? QStringLiteral("image only") : QStringLiteral("model only")},
                           {"box_px", QJsonArray{r.box.left, r.box.top, r.box.right, r.box.bottom}},
                           {"pixels", r.pixels},
                           {"reach_px", r.reach},
                           {"centroid_px", QJsonArray{r.centroid.x, r.centroid.y}}};
            QString line = QStringLiteral("  %1. %2: box [%3, %4] to [%5, %6] px of the image (%7 x %8 px, %9 px in all)")
                               .arg(k)
                               .arg(r.imageOnly ? QStringLiteral("only on the image (the model lacks it: short or thin there)")
                                                : QStringLiteral("only in the model (the image lacks it: the model is long or thick there)"))
                               .arg(r.box.left, 0, 'f', 0).arg(r.box.top, 0, 'f', 0).arg(r.box.right, 0, 'f', 0).arg(r.box.bottom, 0, 'f', 0)
                               .arg(bw, 0, 'f', 0).arg(bh, 0, 'f', 0).arg(r.pixels);
            if (upp > 0) {
                line += QStringLiteral(", about %1 x %2 %3 at the model's depth, reaching %4 %3 beyond the %5 outline")
                            .arg(n0(bw * upp), n0(bh * upp), unitsName(doc.units()), n0(r.reach * upp), r.imageOnly ? QStringLiteral("model's") : QStringLiteral("image's"));
                ro["size"] = QJsonArray{bw * upp, bh * upp};
                ro["reach"] = r.reach * upp;
                ro["area"] = r.pixels * upp * upp;
            }
            // The nearest part: the smallest distance from the piece's pixels to its silhouette.
            const PartMask* best = nullptr;
            double bestD = 1e300;
            const int x0 = std::max(0, int(r.box.left)), x1 = std::min(W - 1, int(r.box.right)), y0 = std::max(0, int(r.box.top)),
                      y1 = std::min(H - 1, int(r.box.bottom));
            for (const PartMask& p : parts) {
                double d = 1e300;
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x) {
                        const size_t i = size_t(y) * size_t(W) + size_t(x);
                        const bool member = r.imageOnly ? (object.mask[i] && !model[i]) : (model[i] && !object.mask[i]);
                        if (member) d = std::min(d, double(p.dist[i]));
                    }
                if (d < bestD) bestD = d, best = &p;
            }
            if (best) {
                const ON_2dPoint pc((best->box.left + best->box.right) / 2, (best->box.top + best->box.bottom) / 2);
                const QString s3 = sideOf3d(best->centre, pc, r.centroid);
                const double dx = r.centroid.x - pc.x, dy = r.centroid.y - pc.y;
                const QString s2 = std::fabs(dx) >= std::fabs(dy) ? (dx < 0 ? QStringLiteral("left") : QStringLiteral("right")) : (dy < 0 ? QStringLiteral("top") : QStringLiteral("bottom"));
                line += QStringLiteral("; nearest part %1 (%2 px away), on its %3 side%4")
                            .arg(partName(best->id))
                            .arg(bestD, 0, 'f', 0)
                            .arg(s2)
                            .arg(s3.isEmpty() ? QString() : QStringLiteral(" on the image, its %1 side in the model").arg(s3));
                if (upp > 0 && bestD <= 3)
                    line += r.imageOnly ? QStringLiteral(": %1 is about %2 short (or thin) there").arg(partName(best->id), n0(r.reach * upp))
                                        : QStringLiteral(": %1 is about %2 too long (or thick) there").arg(partName(best->id), n0(r.reach * upp));
                ro["part"] = qint64(best->id);
                if (const dn::Object* ob = doc.find(best->id); ob && !ob->name.empty()) ro["part_name"] = QString::fromStdString(ob->name);
                ro["part_distance_px"] = bestD;
                ro["side"] = s3.isEmpty() ? s2 : s3.section(QLatin1Char(' '), 0, 0);
                ro["side_image"] = s2;
            }
            lines << line;
            rj.append(ro);
        }
        o["regions"] = rj;
    }
    lines << QStringLiteral("  Compare guesses by the overlap: the closer to 1, the closer the outline (it says nothing about depth along the "
                            "line of sight: check that in a second view); fix the pieces listed one by one, not by rebuilding the whole.");
    numbers["outline"] = o;
    return std::nullopt;
}

// Card 39J1: overlay: where the camera's target and the model's box centre land on the image, against the middle of
// the image's object (its silhouette's box, from outlineMatch's numbers). Far apart: a warning saying which to trust:
// the target on the image's object but the model's centre off: the model is placed off (by about so much); the
// model's centre on the object: the model is placed right (the target only frames the picture); neither: the camera is
// likely not the image's.
QString overlayCentres(const dn::Document& doc, ViewportWidget* vp, const dn::ImageFit& fit, const std::vector<dn::ObjectId>& ids, QJsonObject& numbers)
{
    const dn::Projector project = vp->projector();
    auto toImage = [&](const ON_3dPoint& p) -> std::optional<ON_2dPoint> {
        const ON_2dPoint q = project(p);
        if (!std::isfinite(q.x) || !std::isfinite(q.y)) return std::nullopt;
        return fit.toImage(q);
    };
    ON_BoundingBox box;
    for (dn::ObjectId id : ids)
        if (const dn::Object* o = doc.find(id)) {
            const ON_BoundingBox bb = dn::objectBox(doc, *o);
            if (bb.IsValid()) box.Union(bb);
        }
    if (!box.IsValid()) return {};
    const bool perspective = vp->view() == ViewportWidget::View::Perspective;
    const ON_3dPoint target = vp->targetPoint(), centre = box.Center();
    const auto tp = perspective ? toImage(target) : std::nullopt;
    const auto mp = toImage(centre);
    const QJsonArray ib = numbers.value(QStringLiteral("outline")).toObject().value(QStringLiteral("image_box_px")).toArray();
    std::optional<ON_2dPoint> ip;
    double size = 0;
    if (ib.size() == 4) {
        ip = ON_2dPoint((ib.at(0).toDouble() + ib.at(2).toDouble()) / 2, (ib.at(1).toDouble() + ib.at(3).toDouble()) / 2);
        size = std::hypot(ib.at(2).toDouble() - ib.at(0).toDouble(), ib.at(3).toDouble() - ib.at(1).toDouble());
    }
    QJsonObject c;
    auto px = [](const ON_2dPoint& p) { return QStringLiteral("[%1, %2]").arg(p.x, 0, 'f', 0).arg(p.y, 0, 'f', 0); };
    QStringList s;
    if (tp) c["target_px"] = QJsonArray{tp->x, tp->y}, c["target"] = QJsonArray{target.x, target.y, target.z};
    if (mp) c["model_centre_px"] = QJsonArray{mp->x, mp->y}, c["model_centre"] = QJsonArray{centre.x, centre.y, centre.z};
    if (ip) c["image_object_centre_px"] = QJsonArray{ip->x, ip->y};
    QString line = QStringLiteral("centres on the image (px):");
    if (tp) line += QStringLiteral(" the camera's target %1 %2;").arg(p3(target), px(*tp));
    if (mp) line += QStringLiteral(" the model's box centre %1 %2;").arg(p3(centre), px(*mp));
    // The model's silhouette's box centre: compared with the image's object's (the same kind of centre on both).
    std::optional<ON_2dPoint> sp;
    const QJsonArray mb = numbers.value(QStringLiteral("outline")).toObject().value(QStringLiteral("model_box_px")).toArray();
    if (mb.size() == 4) sp = ON_2dPoint((mb.at(0).toDouble() + mb.at(2).toDouble()) / 2, (mb.at(1).toDouble() + mb.at(3).toDouble()) / 2);
    if (sp) c["model_silhouette_centre_px"] = QJsonArray{sp->x, sp->y};
    if (sp) line += QStringLiteral(" the model's outline's box centre %1;").arg(px(*sp));
    if (ip) line += QStringLiteral(" the image's object's box centre %1.").arg(px(*ip));
    s << line;
    if (ip && mp) {
        const double far = std::max(8.0, 0.05 * size);  // apart: more than 5% of the object's size on the image (8 px at least)
        const ON_2dPoint m2 = sp ? *sp : *mp;
        const double dm = m2.DistanceTo(*ip), dt = tp ? tp->DistanceTo(*ip) : -1;
        c["model_off_px"] = dm;
        if (tp) c["target_off_px"] = dt;
        c["apart_px"] = far;
        // That offset on the image as a move in the model: on the level plane through the model's centre when the camera
        // looks down or up (a model placed off on the ground), else on the plane there facing the camera.
        QString move;
        ON_3dVector look = vp->viewRay(vp->worldToScreen(centre)).Direction();
        if (look.Unitize()) {
            const bool level = std::fabs(look.z) > 0.2;
            const ON_Plane plane = level ? ON_Plane(centre, ON_3dVector::ZAxis) : ON_Plane(centre, look);
            const ON_2dPoint va = fit.toView(m2), vb = fit.toView(*ip);
            const auto a = hit(vp->viewRay(QPointF(va.x, va.y)), plane), b = hit(vp->viewRay(QPointF(vb.x, vb.y)), plane);
            if (a && b) {
                const ON_3dVector d = *b - *a;
                move = QStringLiteral("[%1, %2, %3]%4").arg(n0(d.x), n0(d.y), n0(d.z), level ? QStringLiteral(" (kept at its height)") : QStringLiteral(" (across the view)"));
                c["model_move"] = QJsonArray{d.x, d.y, d.z};
            }
        }
        QString verdict;
        if (dm <= far && (dt < 0 || dt <= far)) {
            verdict = QStringLiteral("they agree (within %1 px): the camera and the model's place match the image.").arg(far, 0, 'f', 0);
            c["verdict"] = QStringLiteral("agree");
        } else if (dm <= far) {
            verdict = QStringLiteral("the model's centre is on the image's object (%1 px) but the camera's target is %2 px off it: the model is placed "
                                     "right; the target only frames the picture (nothing to fix).").arg(dm, 0, 'f', 0).arg(dt, 0, 'f', 0);
            c["verdict"] = QStringLiteral("model right, target off");
        } else if (dt >= 0 && dt <= far) {
            verdict = QStringLiteral("WARNING: the camera's target is on the image's object (%1 px) but the model's box centre is %2 px off it: the "
                                     "model is likely placed off%3 (or a part is missing or extra on one side: see the pieces above).")
                          .arg(dt, 0, 'f', 0).arg(dm, 0, 'f', 0).arg(move.isEmpty() ? QString() : QStringLiteral(": move it by about %1").arg(move));
            c["verdict"] = QStringLiteral("model off");
        } else {
            verdict = QStringLiteral("WARNING: the model's box centre is %1 px off the image's object%2%3: the camera is likely not the image's "
                                     "(match it: set_camera / reference_image op=camera, or give camera= here), or the model is placed off%4.")
                          .arg(dm, 0, 'f', 0)
                          .arg(dt >= 0 ? QStringLiteral(" and the camera's target %1 px off it too").arg(dt, 0, 'f', 0) : QString())
                          .arg(perspective ? QString() : QStringLiteral(" (a parallel view: no target)"))
                          .arg(move.isEmpty() ? QString() : QStringLiteral(" (by about %1)").arg(move));
            c["verdict"] = QStringLiteral("both off");
        }
        s << QStringLiteral("  ") + verdict;
    }
    numbers["centres"] = c;
    return s.join(QLatin1Char('\n'));
}
}  // namespace

// Card 35L-D (the eval's image tasks): what a client did by level, kept while DNURBS runs: each layered plan as it was
// given (cmd logic, action plan, from McpModelingLogic.cpp) and each check against the image (view_proportions,
// overlay). The judge reads them with cmd logic, action read. Not saved with the model.
static QJsonArray& logicLog()
{
    static QJsonArray log;
    return log;
}

QJsonObject MainWindow::mcpReferenceRequest(const QJsonObject& req, const QString& cmd)
{
    if (cmd == u"logic") {
        const QString action = req.value(QStringLiteral("action")).toString();
        if (action == u"read") return {{"ok", true}, {"records", logicLog()}};
        if (action == u"assumptions") {
            // Card 39J1: what a plan took for what one image cannot show ({what, value, basis}), kept with the model as the
            // document text DNURBS.Assumptions (saved in the file; a preview's are put back with the model). set= adds
            // or replaces them by what (drop=true takes one out); left out: read.
            auto& text = m_doc.named().documentText;
            const std::string key = "DNURBS.Assumptions";
            auto it = std::find_if(text.begin(), text.end(), [&](const auto& kv) { return kv.first == key; });
            QJsonArray list = it == text.end() ? QJsonArray() : QJsonDocument::fromJson(QByteArray::fromStdString(it->second)).array();
            if (req.value(QStringLiteral("set")).isArray()) {
                for (const auto& v : req.value(QStringLiteral("set")).toArray()) {
                    const QJsonObject a = v.toObject();
                    const QString what = a.value(QStringLiteral("what")).toString().trimmed();
                    for (qsizetype i = list.size() - 1; i >= 0; --i)
                        if (list.at(i).toObject().value(QStringLiteral("what")).toString().compare(what, Qt::CaseInsensitive) == 0) list.removeAt(i);
                    if (!a.value(QStringLiteral("drop")).toBool()) list.append(a);
                }
                const std::string json = QJsonDocument(list).toJson(QJsonDocument::Compact).toStdString();
                if (it != text.end()) {
                    if (list.isEmpty()) text.erase(it);
                    else it->second = json;
                } else if (!list.isEmpty()) {
                    text.emplace_back(key, json);
                }
            }
            return {{"ok", true}, {"assumptions", list}};
        }
        if (action != u"plan") return refFail(QStringLiteral("logic: action plan, read or assumptions."));
        QJsonObject rec = req.value(QStringLiteral("plan")).toObject();
        rec["kind"] = QStringLiteral("plan");
        rec["objects_before"] = int(m_doc.objects().size());
        logicLog().append(rec);
        QMap<QString, int> per;
        for (const auto& st : rec.value(QStringLiteral("steps")).toArray()) ++per[st.toObject().value(QStringLiteral("level")).toString()];
        QStringList parts;
        for (const char* l : {"relations", "masses", "details", "commands"})
            if (per.value(QLatin1String(l))) parts << QStringLiteral("%1 %2").arg(QLatin1String(l)).arg(per.value(QLatin1String(l)));
        say(QStringLiteral("[AI] plan by level: %1").arg(parts.join(QStringLiteral(", "))));  // i18n: as is (the channel's lines are English)
        return {{"ok", true}};
    }
    const QString name = req.value(QStringLiteral("view")).toString().trimmed();
    ViewportWidget* vp = nullptr;
    for (ViewportWidget* v : m_viewports)
        if (v->title().compare(name, Qt::CaseInsensitive) == 0) vp = v;
    if (name.isEmpty()) vp = activeViewport();
    const QString shownAgain = mcpShowViewport(vp);  // card 37D: a view the layout hid is shown again
    if (!vp || !vp->isVisible()) {
        QStringList shown;
        for (ViewportWidget* v : m_viewports)
            if (v->isVisible()) shown << v->title();
        return refFail(QStringLiteral("No viewport named %1 is shown (shown: %2).").arg(name, shown.join(QStringLiteral(", "))));
    }
    const bool parallel = vp->view() != ViewportWidget::View::Perspective;

    if (cmd == u"proportions") {
        // Card 39B1: reference_image op=measure and op=guess come here (read only, like proportions).
        const QString action = req.value(QStringLiteral("action")).toString();
        if (action == u"measure") return measureOnImage(m_doc, vp, req);
        if (action == u"guess") return guessHidden(m_doc, req);
        if (action == u"ellipse") return ellipseOnImage(vp, m_doc, req);  // card 39F
        if (action == u"widths") return widthsOnImage(m_doc, vp, req);    // card 39H1
        std::vector<dn::ProportionPartSpec> parts;
        auto labelOf = [&](dn::ObjectId id) {
            const dn::Object* o = m_doc.find(id);
            return o && !o->name.empty() ? o->name : "#" + std::to_string(id);
        };
        if (req.value(QStringLiteral("parts")).isObject()) {
            const QJsonObject p = req.value(QStringLiteral("parts")).toObject();
            for (auto it = p.begin(); it != p.end(); ++it) {
                dn::ProportionPartSpec s;
                s.label = it.key().toStdString();
                const QJsonArray ids = it.value().isArray() ? it.value().toArray() : QJsonArray{it.value()};
                for (const auto& v : ids) {
                    if (!m_doc.find(dn::ObjectId(v.toInteger()))) return refFail(QStringLiteral("parts: %1 has no object %2.").arg(it.key()).arg(v.toInteger()));
                    s.ids.push_back(dn::ObjectId(v.toInteger()));
                }
                parts.push_back(std::move(s));
            }
        } else if (req.value(QStringLiteral("ids")).isArray()) {
            for (const auto& v : req.value(QStringLiteral("ids")).toArray()) {
                const auto id = dn::ObjectId(v.toInteger());
                if (!m_doc.find(id)) return refFail(QStringLiteral("No object %1.").arg(v.toInteger()));
                parts.push_back({labelOf(id), {id}});
            }
        } else if (req.value(QStringLiteral("names")).isArray()) {
            for (const auto& v : req.value(QStringLiteral("names")).toArray()) {
                dn::ProportionPartSpec s;
                s.label = v.toString().toStdString();
                for (const dn::Object& o : m_doc.objects())
                    if (QString::fromStdString(o.name).compare(v.toString(), Qt::CaseInsensitive) == 0) s.ids.push_back(o.id);
                if (s.ids.empty()) return refFail(QStringLiteral("No object is named %1 (find_objects lists names).").arg(v.toString()));
                parts.push_back(std::move(s));
            }
        } else {
            parts = dn::defaultProportionParts(m_doc, req.value(QStringLiteral("curves")).toBool());
        }
        if (parts.empty() && req.contains(QStringLiteral("sections"))) {  // card 39H1: no model yet: the image alone
            QJsonObject w = req;
            QJsonArray at;
            for (const auto& v : req.value(QStringLiteral("sections")).toArray()) at.append(v.isObject() ? v.toObject().value(QStringLiteral("at")) : v);
            w["at"] = at;
            const QString axis = req.value(QStringLiteral("axis")).toString(QStringLiteral("z")).toLower();
            if (req.value(QStringLiteral("axis")).isArray() && req.value(QStringLiteral("axis")).toArray().size() == 3)
                return refFail(QStringLiteral("sections on an empty scene read the image alone: axis is \"z\" (vertical on the image), \"x\" (horizontal) or two image points [[x1, y1], [x2, y2]]."));
            if (axis == u"z") w["axis"] = QStringLiteral("vertical");
            else if (axis == u"x" || axis == u"y") w["axis"] = QStringLiteral("horizontal");
            return widthsOnImage(m_doc, vp, w, QStringLiteral("The scene shows no objects: sections read from the image alone (as reference_image op=widths): "
                                                              "positions from the object's end, in %1 when known= / units_per_px= gives a scale, else in image pixels.")
                                                   .arg(unitsName(m_doc.units())));
        }
        // Card 39J1: path= is read by sections= and outline=true only; given without either it is used, not ignored: the
        // model's outline compared with that image (as outline=true), and said so.
        const bool pathGiven = !req.value(QStringLiteral("path")).toString().trimmed().isEmpty();
        const bool pathAlone = pathGiven && !req.contains(QStringLiteral("sections")) && !req.contains(QStringLiteral("outline"));
        if (parts.empty() && pathAlone)
            return refFail(QStringLiteral("view_proportions path= reads that image with sections= (widths at heights) or outline=true (the model's outline "
                                          "against it), and the scene shows no objects: to read the image alone give sections=[...] here or use "
                                          "reference_image op=widths path=<the image> (known={\"height\": H} for a scale)."));
        if (parts.empty()) return refFail(QStringLiteral("Nothing to measure: the model shows no objects with faces (curves=true counts curves)."));
        const dn::ViewProportions v = dn::measureViewProportions(m_doc, vp->projector(), vp->width(), vp->height(), parts);
        // Card 37D: the reference image measured from the parts' boxes the client gives (pixels of the image): its ratios
        // are the wanted ones, compared with the model's here.
        std::optional<dn::ViewProportions> img;
        std::optional<dn::PixelBox> imageWhole;  // card 39B1: where sections= reads the image
        if (req.contains(QStringLiteral("image"))) {
            if (!req.value(QStringLiteral("image")).isObject())
                return refFail(QStringLiteral("image is {\"whole\": [[x1, y1], [x2, y2]], \"<part>\": [...]}: each part's box on the reference image, "
                                              "pixels from its top left (two opposite corners, or more points round it)."));
            std::vector<dn::ImagePartBox> boxes;
            const QJsonObject io = req.value(QStringLiteral("image")).toObject();
            for (auto it = io.begin(); it != io.end(); ++it) {
                std::vector<std::pair<double, double>> pts;
                const QJsonArray a = it.value().toArray();
                if (a.size() == 4 && a.at(0).isDouble()) {
                    pts = {{a.at(0).toDouble(), a.at(1).toDouble()}, {a.at(2).toDouble(), a.at(3).toDouble()}};
                } else {
                    for (const auto& p : a)
                        if (p.toArray().size() == 2) pts.emplace_back(p.toArray().at(0).toDouble(), p.toArray().at(1).toDouble());
                }
                if (pts.size() < 2 || pts.size() != size_t(a.size()))
                    return refFail(QStringLiteral("image: %1 is not a box: give two opposite corners [[x1, y1], [x2, y2]] (or [x1, y1, x2, y2], or more points round it), pixels of the image.").arg(it.key()));
                dn::ImagePartBox b;
                b.label = it.key().toStdString();
                b.left = b.right = pts.front().first, b.top = b.bottom = pts.front().second;
                for (const auto& [x, y] : pts) b.left = std::min(b.left, x), b.right = std::max(b.right, x), b.top = std::min(b.top, y), b.bottom = std::max(b.bottom, y);
                if (b.right - b.left <= 0 && b.bottom - b.top <= 0) return refFail(QStringLiteral("image: %1's box has no size.").arg(it.key()));
                if (it.key().compare(QStringLiteral("whole"), Qt::CaseInsensitive) == 0) imageWhole = dn::PixelBox{b.left, b.top, b.right, b.bottom};
                boxes.push_back(std::move(b));
            }
            if (boxes.empty()) return refFail(QStringLiteral("image: give at least the whole object's box."));
            img = dn::imageProportions(boxes);
        }
        std::vector<std::pair<std::string, double>> wanted;
        auto fromImage = [&](const std::string& expr) -> std::optional<QString> {
            std::string why;
            const auto r = dn::viewRatio(*img, expr, &why);
            if (!r) return QStringLiteral("compare: %1 cannot be measured on the image: %2.").arg(QString::fromStdString(expr), QString::fromStdString(why));
            wanted.emplace_back(expr, *r);
            return std::nullopt;
        };
        const QJsonValue cmpV = req.value(QStringLiteral("compare"));
        if (cmpV.isArray()) {  // card 37D: expressions only, their values from the image
            if (!img) return refFail(QStringLiteral("compare as a list (expressions only) takes their values from image=: give the parts' boxes on the image."));
            for (const auto& e : cmpV.toArray())
                if (auto bad = fromImage(e.toString().toStdString())) return refFail(*bad);
        }
        const QJsonObject cmp = cmpV.toObject();
        for (auto it = cmp.begin(); it != cmp.end(); ++it) {
            if (img && it.value().toString() == u"image") {
                if (auto bad = fromImage(it.key().toStdString())) return refFail(*bad);
                continue;
            }
            if (!it.value().isDouble()) return refFail(QStringLiteral("compare: %1 is not a number%2.").arg(it.key(), img ? QStringLiteral(" (or \"image\": its value measured on the image)") : QString()));
            wanted.emplace_back(it.key().toStdString(), it.value().toDouble());
        }
        if (img && !cmpV.isArray() && cmp.isEmpty())
            for (const std::string& e : dn::sharedRatios(*img, v))
                if (dn::viewRatio(*img, e, nullptr) && dn::viewRatio(v, e, nullptr)) fromImage(e);
        const double tol = req.contains(QStringLiteral("tol")) ? req.value(QStringLiteral("tol")).toDouble() : 0.05;
        const auto compared = dn::compareViewRatios(v, wanted, tol);
        const double upp = parallel && vp->pixelsPerUnit() > 0 ? 1.0 / vp->pixelsPerUnit() : 0.0;
        QJsonObject numbers{{"view", vp->title()}, {"size", QJsonArray{vp->width(), vp->height()}}, {"perspective", !parallel},
                            {"symmetry", v.symmetry}, {"accuracy", v.whole.height() > 0 ? v.cell / v.whole.height() : 0.0}};
        if (upp > 0) numbers["units_per_pixel"] = upp;
        if (v.whole.shown) {
            QJsonObject w = partJson(v.whole, v.whole);
            w["box_view"] = QJsonArray{v.whole.left / std::max(1, vp->width()), v.whole.top / std::max(1, vp->height()),
                                       v.whole.right / std::max(1, vp->width()), v.whole.bottom / std::max(1, vp->height())};
            numbers["whole"] = w;
        }
        QJsonArray ps;
        for (const auto& p : v.parts) ps.append(partJson(p, v.whole));
        numbers["parts"] = ps;
        QJsonArray gaps;
        const double h = std::max(v.whole.height(), 1e-9);
        for (const auto& g : v.gaps)
            gaps.append(QJsonObject{{"a", QString::fromStdString(v.parts[g.a].label)}, {"b", QString::fromStdString(v.parts[g.b].label)},
                                    {"gap", g.pixels / h}, {"overlap", g.overlap}});
        numbers["gaps"] = gaps;
        QJsonObject cmpOut;
        for (const auto& c : compared)
            cmpOut[QString::fromStdString(c.expr)] = c.error.empty() ? QJsonValue(QJsonObject{{"want", c.want}, {"got", c.got}, {"off", c.off}, {"ok", c.ok}})
                                                                    : QJsonValue(QJsonObject{{"error", QString::fromStdString(c.error)}});
        if (!compared.empty()) numbers["compare"] = cmpOut;
        int okCount = 0;
        for (const auto& c : compared) okCount += c.error.empty() && c.ok;
        logicLog().append(QJsonObject{{"kind", "proportions"}, {"view", vp->title()}, {"compared", int(compared.size())}, {"within", okCount},
                                      {"objects", int(m_doc.objects().size())}});  // card 35L-D
        std::string text = dn::viewProportionsText(v, compared, vp->title().toStdString() + (parallel ? " (parallel)" : " (perspective)"), upp);
        if (img) {  // card 37D: what the image's boxes give, before the comparison
            const dn::ProjectedPart& w = img->whole;
            const double H = std::max(w.height(), 1e-9);
            QStringList lines;
            lines << QStringLiteral("the reference image, from the boxes given (%1 x %2 px, w/h %3):").arg(w.width(), 0, 'f', 0).arg(w.height(), 0, 'f', 0).arg(w.width() / H, 0, 'f', 3);
            for (const auto& p : img->parts) {
                const bool inModel = std::any_of(v.parts.begin(), v.parts.end(), [&](const dn::ProjectedPart& q) {
                    return QString::fromStdString(q.label).compare(QString::fromStdString(p.label), Qt::CaseInsensitive) == 0;
                });
                lines << QStringLiteral("- %1: w %2 h %3 (fractions of the whole's height), x %4..%5 y %6..%7%8")
                             .arg(QString::fromStdString(p.label)).arg(p.width() / H, 0, 'f', 3).arg(p.height() / H, 0, 'f', 3)
                             .arg((p.left - w.left) / std::max(w.width(), 1e-9), 0, 'f', 2).arg((p.right - w.left) / std::max(w.width(), 1e-9), 0, 'f', 2)
                             .arg((p.top - w.top) / H, 0, 'f', 2).arg((p.bottom - w.top) / H, 0, 'f', 2)
                             .arg(inModel ? QString() : QStringLiteral(" (no part of the model has this name: name_object names one, or give parts=)"));
            }
            lines << QStringLiteral("compare below: want = the image's ratio, got = the model's in %1. They match only when the view's camera is the "
                                    "image's (set_camera; reference_image op=camera).").arg(vp->title());
            text = lines.join(QLatin1Char('\n')).toStdString() + "\n" + text;
            numbers["image_whole_wh"] = w.width() / H;
        }
        if (req.contains(QStringLiteral("sections"))) {  // card 39B1: widths at heights, the image's against the model's
            QStringList lines;
            QJsonArray secs;
            if (auto bad = sectionWidths(m_doc, vp, req, v.whole.ids, imageWhole, lines, secs, &numbers)) return refFail(*bad);
            text += lines.join(QLatin1Char('\n')).toStdString() + "\n";
            numbers["sections"] = secs;
        }
        if (req.value(QStringLiteral("outline")).toBool() || pathAlone) {  // card 39G1: the model's outline against the image's
            QStringList lines;
            if (pathAlone)  // card 39J1
                lines << QStringLiteral("path= given without sections= or outline=: the image is compared as outline=true (sections=[...] reads widths at "
                                        "heights against it instead; outline=false leaves the image out).");
            if (auto bad = outlineMatch(m_doc, vp, req, v.whole.ids, imageWhole, lines, numbers)) return refFail(*bad);
            text += lines.join(QLatin1Char('\n')).toStdString() + "\n";
        }
        if (!shownAgain.isEmpty()) text = shownAgain.toStdString() + "\n" + text;
        return {{"ok", true}, {"text", QString::fromStdString(text)}, {"numbers", numbers}};
    }

    if (cmd == u"reference") {
        const QString action = req.value(QStringLiteral("action")).toString();
        if (action == u"remove") {
            const bool had = vp->viewBitmap().has_value();
            vp->setViewBitmap(std::nullopt);
            say(QStringLiteral("[AI] reference image taken off %1").arg(vp->title()));  // i18n: as is (the channel's lines are English)
            return {{"ok", true}, {"text", had ? QStringLiteral("%1's background image taken off.").arg(vp->title())
                                               : QStringLiteral("%1 had no background image.").arg(vp->title())}};
        }
        const QString path = req.value(QStringLiteral("path")).toString().trimmed();
        QImageReader reader(path);
        const QSize size = reader.size();
        if (!QFileInfo(path).isFile() || !size.isValid() || size.isEmpty())
            return refFail(QStringLiteral("%1 cannot be read as an image (give an absolute path to a PNG, JPEG ...).").arg(path));
        dn::ViewBitmap b;
        b.path = QFileInfo(path).absoluteFilePath().toStdString();
        const QString mode = req.value(QStringLiteral("mode")).toString(parallel ? QStringLiteral("plane") : QStringLiteral("screen"));
        b.screen = mode == u"screen";
        b.gray = req.value(QStringLiteral("gray")).toBool();
        b.opacity = std::clamp(req.value(QStringLiteral("opacity")).toDouble(1.0), 0.0, 1.0);
        QString where;
        if (!b.screen) {
            const double aspect = double(size.height()) / double(size.width());
            double width = req.value(QStringLiteral("width")).toDouble();
            if (!(width > 0)) width = parallel && vp->pixelsPerUnit() > 0 ? vp->width() / vp->pixelsPerUnit() : 1000.0;
            b.width = width;
            b.height = width * aspect;
            b.plane = vp->cplane();
            const QJsonArray o = req.value(QStringLiteral("origin")).toArray();
            if (o.size() == 3) {
                b.plane.origin = ON_3dPoint(o.at(0).toDouble(), o.at(1).toDouble(), o.at(2).toDouble());
            } else {
                const ON_3dPoint c = b.plane.ClosestPointTo(parallel ? vp->viewCentre() : b.plane.origin);
                b.plane.origin = c - (b.width / 2) * b.plane.xaxis - (b.height / 2) * b.plane.yaxis;
            }
            b.plane.UpdateEquation();
            where = QStringLiteral("on its construction plane, lower left at [%1, %2, %3], %4 x %5 model units")
                        .arg(b.plane.origin.x, 0, 'g', 6).arg(b.plane.origin.y, 0, 'g', 6).arg(b.plane.origin.z, 0, 'g', 6)
                        .arg(b.width, 0, 'g', 6).arg(b.height, 0, 'g', 6);
        } else {
            const auto r = dn::fittedRect(size.width(), size.height(), vp->width(), vp->height());
            where = QStringLiteral("fixed to the screen, fitted: %1 x %2 px at %3, %4 of the view's %5 x %6")
                        .arg(r[2], 0, 'f', 0).arg(r[3], 0, 'f', 0).arg(r[0], 0, 'f', 0).arg(r[1], 0, 'f', 0).arg(vp->width()).arg(vp->height());
        }
        vp->setViewBitmap(b);
        say(QStringLiteral("[AI] reference image in %1: %2").arg(vp->title(), QFileInfo(path).fileName()));  // i18n: as is
        return {{"ok", true},
                {"text", QStringLiteral("%1 (%2 x %3 px) in %4 as its background image, %5%6%7. It is drawn behind the model; "
                                        "reference_image op=overlay shows it over a screenshot. BackgroundBitmap Remove (or op=remove) takes it off.")
                             .arg(QFileInfo(path).fileName()).arg(size.width()).arg(size.height()).arg(vp->title(), where,
                                  b.opacity < 1 ? QStringLiteral(", opacity %1").arg(b.opacity, 0, 'g', 3) : QString(),
                                  b.gray ? QStringLiteral(", in grays") : QString())}};
    }

    if (cmd == u"overlay") {
        logicLog().append(QJsonObject{{"kind", "overlay"}, {"view", vp->title()}, {"objects", int(m_doc.objects().size())}});  // card 35L-D
        QString path = req.value(QStringLiteral("path")).toString().trimmed();
        if (path.isEmpty() && vp->viewBitmap()) path = QString::fromStdString(vp->viewBitmap()->path);
        if (path.isEmpty()) return refFail(QStringLiteral("Give path (the image), or place one in %1 first (op=place).").arg(vp->title()));
        QImage ref(path);
        if (ref.isNull()) return refFail(QStringLiteral("%1 cannot be read as an image.").arg(path));
        ref.setDevicePixelRatio(1.0);  // card 37D: a name ending @2x is not drawn at half its size
        // Card 39J1: camera={eye, target, lens ...}: the overlay drawn (and scored) with that camera, the view's own put
        // back afterwards (overlay changes nothing).
        struct CameraBack {
            ViewportWidget* vp;
            std::optional<ViewportWidget::ViewState> was;
            ~CameraBack()
            {
                if (was) vp->setViewState(*was);
            }
        } cameraBack{vp, std::nullopt};
        if (req.value(QStringLiteral("camera")).isObject()) {
            cameraBack.was = vp->viewState();
            const QString why = setCameraFromRequest(vp, req.value(QStringLiteral("camera")).toObject());
            if (!why.isEmpty()) return refFail(QStringLiteral("camera: %1").arg(why));
        }
        // Card 39B1: side_by_side asked by side= or by mode= (clients wrote both); style=lines (default) draws the model's
        // lines in a colour of their own over the image on white, style=blend the view's screenshot with the image over it.
        const bool side = req.value(QStringLiteral("side")).toString() == u"side_by_side" || req.value(QStringLiteral("mode")).toString() == u"side_by_side";
        const QString style = req.value(QStringLiteral("style")).toString(QStringLiteral("lines")).trimmed().toLower();
        if (style != u"lines" && style != u"blend") return refFail(QStringLiteral("style is lines (the model's lines in colour over the image) or blend (the screenshot under the image)."));
        const double opacity = std::clamp(req.value(QStringLiteral("opacity")).toDouble(0.5), 0.0, 1.0);
        const auto r = dn::fittedRect(ref.width(), ref.height(), vp->width(), vp->height());
        const dn::ImageFit fit = dn::ImageFit::of(ref.width(), ref.height(), vp->width(), vp->height());
        // Card 39B1: a region of the image (its pixels) drawn larger: the view drawn again up to 4 times its size.
        std::optional<QRectF> region;
        if (req.contains(QStringLiteral("region"))) {
            const auto b = boxOf(req.value(QStringLiteral("region")));
            if (!b || b->right - b->left < 2 || b->bottom - b->top < 2)
                return refFail(QStringLiteral("region is [x1, y1, x2, y2] (or [[x1, y1], [x2, y2]]): a box on the image, its pixels from the top left."));
            const ON_2dPoint a = fit.toView(ON_2dPoint(b->left, b->top)), c = fit.toView(ON_2dPoint(b->right, b->bottom));
            const QRectF rv = QRectF(QPointF(a.x, a.y), QPointF(c.x, c.y)).intersected(QRectF(0, 0, vp->width(), vp->height()));
            if (rv.width() < 1 || rv.height() < 1) return refFail(QStringLiteral("region lies outside the image."));
            region = rv;
        }
        const double k = region ? std::clamp(900.0 / std::max(region->width(), region->height()), 1.0, 4.0) : 1.0;
        const int W = std::max(1, int(std::lround(vp->width() * k))), H = std::max(1, int(std::lround(vp->height() * k)));
        // The model: drawn alone (Technical: its outlines and edges, hidden lines left out) on nothing, then its pixels
        // recoloured; or the view's screenshot.
        QString note;
        QImage model;
        bool lines = style == u"lines";
        QColor colour(req.value(QStringLiteral("colour")).toString(QStringLiteral("#e0147a")));
        if (!colour.isValid()) colour = QColor(0xe0, 0x14, 0x7a);
        // Card 39G2: seams=true (default) also draws where faces join smoothly (a fillet's or a blend's edges with its
        // neighbours), thinner, in seam_colour, so fillet radii can be compared line by line.
        const bool seams = req.value(QStringLiteral("seams")).toBool(true);
        QColor seamColour(req.value(QStringLiteral("seam_colour")).toString(QStringLiteral("#0a7de0")));
        if (!seamColour.isValid()) seamColour = QColor(0x0a, 0x7d, 0xe0);
        qint64 seamPixels = 0;
        if (lines) {
            ViewportWidget::CaptureOptions o;
            o.width = W, o.height = H, o.transparent = true, o.hideSelection = true, o.mode = ViewportWidget::DisplayMode::Technical;
            if (seams) o.smoothJoins = QColor(0, 0, 255);  // marked pure blue, recoloured below
            QString why;
            model = vp->capture(o, &why).convertToFormat(QImage::Format_ARGB32);
            if (model.isNull()) {
                lines = false;
                note = QStringLiteral(" (The model could not be drawn alone: %1; drawn as style=blend.)").arg(why);
            } else {
                seamPixels = recolourModelLines(model, colour, seams ? std::optional<QColor>(seamColour) : std::nullopt);
            }
        }
        if (!lines) {
            // Card 37D: the view drawn now (its camera as set), at the view's own size in points: the grab of a high-density
            // screen is twice that in pixels and says so (device pixel ratio 2), which drew the image twice as large before.
            vp->update();
            model = vp->grab().toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
            if (model.isNull()) return refFail(QStringLiteral("%1 gave no picture.").arg(vp->title()));
            if (model.width() != W || model.height() != H) model = model.scaled(W, H, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
        model.setDevicePixelRatio(1.0);
        const QRectF fitK(r[0] * k, r[1] * k, r[2] * k, r[3] * k);
        auto layer = [&](bool withImage, double imageOpacity, bool withModel) {
            QImage c(W, H, QImage::Format_ARGB32_Premultiplied);
            c.fill(Qt::white);
            QPainter p(&c);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            if (!lines && withModel) p.drawImage(0, 0, model);
            if (withImage) {
                p.setOpacity(imageOpacity);
                p.drawImage(fitK, ref);
                p.setOpacity(1);
            }
            if (lines && withModel) p.drawImage(0, 0, model);
            return c;
        };
        const QRect crop = region ? QRectF(region->left() * k, region->top() * k, region->width() * k, region->height() * k).toAlignedRect().intersected(QRect(0, 0, W, H))
                                  : QRect(0, 0, W, H);
        QImage out;
        if (side) {
            const QImage left = layer(true, 1.0, false).copy(crop), right = layer(false, 0, true).copy(crop);
            out = QImage(crop.width() * 2, crop.height(), QImage::Format_ARGB32_Premultiplied);
            out.fill(Qt::white);
            QPainter p(&out);
            p.drawImage(0, 0, left);
            p.drawImage(crop.width(), 0, right);
            p.setPen(QColor(120, 120, 120));
            p.drawLine(crop.width(), 0, crop.width(), crop.height());
        } else {
            out = layer(true, opacity, true).copy(crop);
        }
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        out.save(&buf, "PNG");
        const QString name = QFileInfo(path).fileName();
        QString text;
        if (side)
            text = QStringLiteral("Left: %1, fitted into %2's size; right: %2 (%3 x %4 px), %5.")
                       .arg(name, vp->title()).arg(vp->width()).arg(vp->height())
                       .arg(lines ? QStringLiteral("the model's lines in %1 on white").arg(colour.name()) : QStringLiteral("as the view shows it"));
        else if (lines)
            text = QStringLiteral("%1 over %2 (%3 x %4 px), fitted the way a screen-fixed background image is: the image in its own colours at opacity %5 "
                                  "(1: fully, 0: not at all) on white, the model's lines (outlines and edges, hidden ones left out) in %6 on top, "
                                  "its faces a faint tint of it. style=blend: the view's screenshot under the image instead.")
                       .arg(name, vp->title()).arg(vp->width()).arg(vp->height()).arg(opacity, 0, 'g', 3).arg(colour.name());
        else
            text = QStringLiteral("%1 over %2 (%3 x %4 px), fitted the way a screen-fixed background image is, at opacity %5 (1: only the image, "
                                  "0: only the view).")
                       .arg(name, vp->title()).arg(vp->width()).arg(vp->height()).arg(opacity, 0, 'g', 3);
        if (lines) text += overlaySeamsNote(seams, seamPixels, seamColour);  // card 39G2
        if (region) {
            const auto b = boxOf(req.value(QStringLiteral("region")));
            text += QStringLiteral(" Only the region [%1, %2] to [%3, %4] px of the image, drawn %5 times larger (the view drawn again that large).")
                        .arg(b->left, 0, 'f', 0).arg(b->top, 0, 'f', 0).arg(b->right, 0, 'f', 0).arg(b->bottom, 0, 'f', 0).arg(k, 0, 'f', 1);
        }
        text += note;
        // Card 37D: the camera it was drawn with, to compare with the image's.
        QString camera;
        if (!parallel)
            camera = QStringLiteral(" Camera: eye [%1, %2, %3], target [%4, %5, %6], lens %7.")
                         .arg(vp->cameraLocation().x, 0, 'f', 1).arg(vp->cameraLocation().y, 0, 'f', 1).arg(vp->cameraLocation().z, 0, 'f', 1)
                         .arg(vp->targetPoint().x, 0, 'f', 1).arg(vp->targetPoint().y, 0, 'f', 1).arg(vp->targetPoint().z, 0, 'f', 1)
                         .arg(vp->lensLength(), 0, 'f', 1);
        QString empty = mcpViewEmptyNote(vp);
        if (!empty.isEmpty()) empty.prepend(QLatin1Char(' '));
        // Card 39J1: the numbers with the picture: the outlines' overlap (intersection over union, see-through holes
        // the image's backdrop, not the object), where they differ (39H1's pieces), and where the camera's target and
        // the model's box centre land on the image against the image's object.
        QJsonObject numbers;
        QString scored;
        if (req.value(QStringLiteral("score")).toBool(true)) {
            std::vector<dn::ObjectId> ids;
            for (const auto& p : dn::defaultProportionParts(m_doc, false)) ids.insert(ids.end(), p.ids.begin(), p.ids.end());
            if (!ids.empty()) {
                QJsonObject sreq = req;
                sreq["path"] = path;
                QStringList lines;
                if (auto bad = outlineMatch(m_doc, vp, sreq, ids, std::nullopt, lines, numbers)) lines << QStringLiteral("outline: %1").arg(*bad);
                scored = QLatin1Char('\n') + lines.join(QLatin1Char('\n')) + QLatin1Char('\n') + overlayCentres(m_doc, vp, fit, ids, numbers);
            }
        }
        return {{"ok", true}, {"png", QString::fromLatin1(png.toBase64())}, {"numbers", numbers},
                {"text", (shownAgain.isEmpty() ? QString() : shownAgain + QLatin1Char(' ')) + text + camera + empty + scored}};
    }
    return refFail(QStringLiteral("%1 is not a reference request.").arg(cmd));
}

// ---- Card 37D (docs/commands/batch37_plan.md): views named by MCP, fitting a view, an empty view's note.
QString MainWindow::mcpShowViewport(ViewportWidget* vp)
{
    if (!vp || vp->isVisible() || !m_viewports.contains(vp)) return {};
    // One view maximized or shown alone (OneView, a double click on a title): the four views again, cameras kept.
    m_layout.fourView();
    m_maximized = nullptr;
    applyLayout();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    if (!vp->isVisible()) return {};
    say(QStringLiteral("[AI] four views shown again (for %1)").arg(vp->title()));  // i18n: as is (the channel's lines are English)
    return QStringLiteral("%1 was hidden by the layout (one view shown): the four views are shown again.").arg(vp->title());
}

QString MainWindow::mcpFitView(ViewportWidget* vp, const QJsonValue& fit)
{
    ON_BoundingBox box;
    if (fit.isBool()) {
        if (!fit.toBool()) return {};
        box = dn::zoomBox(m_doc, false);
        if (const ON_BoundingBox n = vp->nodePreviewBox(); n.IsValid()) box.Union(n);  // card 77I (B13): node previews too
        if (!box.IsValid()) return QStringLiteral("fit: the model shows no objects to fit.");
    } else if (fit.isArray() && !fit.toArray().isEmpty()) {
        for (const auto& v : fit.toArray()) {
            const dn::Object* o = m_doc.find(dn::ObjectId(v.toInteger()));
            if (!o) return QStringLiteral("fit: there is no object %1 (get_scene lists them).").arg(v.toInteger());
            const ON_BoundingBox b = dn::objectBox(m_doc, *o);
            if (b.IsValid()) box.Union(b);
        }
        if (!box.IsValid()) return QStringLiteral("fit: those objects have no size to fit.");
    } else {
        return QStringLiteral("fit is true (every shown object, as ZoomExtents) or a list of object ids.");
    }
    if (vp->locked()) return QStringLiteral("%1 is locked: send \"locked\": false first.").arg(vp->title());
    vp->zoomTo(box);
    updateCameraGlyphs();
    return {};
}

QString MainWindow::mcpViewEmptyNote(ViewportWidget* vp) const
{
    const ON_BoundingBox box = dn::zoomBox(m_doc, false);
    if (!box.IsValid()) return QStringLiteral("The view shows nothing: the model has no shown objects.");
    ON_3dPoint corners[8];
    box.GetCorners(corners);
    QRectF seen;
    bool any = false;
    for (const ON_3dPoint& c : corners) {
        if (!vp->inFrontOfCamera(c)) continue;
        const QPointF q = vp->worldToScreen(c);
        if (!std::isfinite(q.x()) || !std::isfinite(q.y())) continue;
        seen = any ? seen.united(QRectF(q, QSizeF(0.01, 0.01))) : QRectF(q, QSizeF(0.01, 0.01));
        any = true;
    }
    if (!any || !seen.intersects(QRectF(vp->rect())))
        return QStringLiteral("The view shows nothing of the model: it lies off the view or behind the camera (set_camera fit=true frames it).");
    if (seen.width() < 6 && seen.height() < 6)
        return QStringLiteral("The model is only a dot in this view (set_camera fit=true frames it).");
    return {};
}
