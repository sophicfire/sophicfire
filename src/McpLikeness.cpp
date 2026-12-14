// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card LIKE (docs/commands/likeness.md): see McpLikeness.h. Messages are for the AI client (not translated).
#include "McpLikeness.h"

#include <algorithm>
#include <cmath>

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QPainter>
#include <QPainterPath>

namespace dnmcp::likeness {

namespace {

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

std::optional<ON_3dPoint> point3(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (a.size() != 3) return std::nullopt;
    return ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
}

int axisOf(const QString& s)
{
    const QString a = s.trimmed().toLower();
    return a == u"x" ? 0 : a == u"y" ? 1 : a == u"z" ? 2 : a == u"none" ? -1 : -3;
}

// The direction a view looks along (its depth axis), by name, for a length axis.
int depthOf(const QString& view, int L)
{
    const int A = L == 0 ? 1 : 0;
    const QString v = view.toLower();
    if (v == u"side") return L == 2 ? 1 : A;  // card CAGEFIX (1): a tall subject's side is Front, its front Right
    if (v == u"top" || v == u"plan" || v == u"bottom") return 2;
    if (v == u"front" || v == u"rear") return L == 2 ? 0 : L;
    if (v == u"right" || v == u"left") return 0;
    if (v == u"back") return 1;
    return -1;
}

}  // namespace

QString defaultDir() { return QDir::temp().filePath(QStringLiteral("sophicfire-likeness")); }

bool requestOf(const QJsonObject& req, std::optional<dn::LikenessRequest>& out, QString& why)
{
    const QJsonValue lv = req.value(QStringLiteral("likeness"));
    bool asked = lv.isObject() || (lv.isBool() && lv.toBool());
    for (const auto& c : req.value(QStringLiteral("checks")).toArray())
        asked = asked || c.toString().trimmed().toLower() == u"likeness";
    if (req.value(QStringLiteral("checks")).toString().contains(QStringLiteral("likeness"))) asked = true;
    if (!asked) return true;
    dn::LikenessRequest q;
    const QJsonObject o = lv.toObject();
    static const QStringList keys = {QStringLiteral("views"), QStringLiteral("length_axis"), QStringLiteral("resolution"), QStringLiteral("half"),
                                     QStringLiteral("landmarks"), QStringLiteral("lines"), QStringLiteral("turns"), QStringLiteral("max_turns"),
                                     QStringLiteral("images"), QStringLiteral("limits"), QStringLiteral("pictures"), QStringLiteral("inline"),
                                     QStringLiteral("silhouettes"), QStringLiteral("regions"), QStringLiteral("add_turns"),
                                     QStringLiteral("turns_seconds"), QStringLiteral("small_parts"), QStringLiteral("drawing"), QStringLiteral("drawing_stations")};
    for (auto it = o.begin(); it != o.end(); ++it)
        if (!keys.contains(it.key())) {
            why = QStringLiteral("likeness has no \"%1\" (it takes %2).").arg(it.key(), keys.join(QStringLiteral(", ")));
            return false;
        }
    for (const auto& v : o.value(QStringLiteral("views")).toArray()) q.views.push_back(v.toString().toStdString());
    if (o.value(QStringLiteral("views")).isString())
        for (const QString& v : o.value(QStringLiteral("views")).toString().split(QLatin1Char(','), Qt::SkipEmptyParts)) q.views.push_back(v.trimmed().toStdString());
    if (const QJsonValue a = o.value(QStringLiteral("length_axis")); a.isString()) {
        const int ax = axisOf(a.toString());
        if (ax < 0 || ax > 2) {
            why = QStringLiteral("likeness length_axis is \"x\" or \"y\" (the horizontal axis the object's length runs along), or \"z\" for a tall subject (a column, a tower, a vase: side = Front, front = Right).");
            return false;
        }
        q.lengthAxis = ax;
    }
    if (o.value(QStringLiteral("resolution")).isDouble()) q.resolution = o.value(QStringLiteral("resolution")).toInt();
    if (const QJsonValue h = o.value(QStringLiteral("half")); h.isString()) {
        const QString t = h.toString().trimmed().toLower();
        if (t == u"auto") q.halfAxis = -2;
        else {
            const int ax = axisOf(t);
            if (ax == -3) {
                why = QStringLiteral("likeness half is \"auto\" (default), \"none\", \"x\", \"y\" or \"z\" (ours is a half on that axis's + side, mirrored).");
                return false;
            }
            q.halfAxis = ax;
        }
    }
    q.silhouettes = o.value(QStringLiteral("silhouettes")).toBool(true);
    // landmarks: true (suggest), or a list of {name, ours, ref}
    const QJsonValue lm = o.value(QStringLiteral("landmarks"));
    if (lm.isBool()) q.landmarks = lm.toBool();
    for (const auto& v : lm.toArray()) {
        const QJsonObject m = v.toObject();
        dn::LikenessLandmark L;
        L.name = m.value(QStringLiteral("name")).toString().toStdString();
        L.ours = point3(m.value(QStringLiteral("ours")));
        L.ref = point3(m.value(QStringLiteral("ref")));
        if (!L.ref) L.ref = point3(m.value(QStringLiteral("reference")));
        if (L.name.empty() || (!L.ours && !L.ref)) {
            why = QStringLiteral("each landmark is {\"name\": \"nose tip\", \"ours\": [x, y, z], \"ref\": [x, y, z]} (or place point objects named landmark:NAME and landmark.ref:NAME).");
            return false;
        }
        q.marks.push_back(L);
        q.landmarks = q.landmarks || m.value(QStringLiteral("suggest")).toBool();
    }
    // lines
    for (const auto& v : o.value(QStringLiteral("lines")).toArray()) {
        const QJsonObject m = v.toObject();
        dn::LikenessLineSpec s;
        s.name = m.value(QStringLiteral("name")).toString().toStdString();
        const QJsonValue ov = m.value(QStringLiteral("ours"));
        if (ov.isDouble()) s.oursId = dn::ObjectId(ov.toDouble());
        else if (ov.isString()) {
            // "#5/loop:shoulder" or "5"
            QString t = ov.toString().trimmed();
            if (t.startsWith(QLatin1Char('#'))) t = t.mid(1);
            const int slash = t.indexOf(QLatin1Char('/'));
            s.oursId = dn::ObjectId(t.left(slash < 0 ? t.size() : slash).toLongLong());
            if (slash >= 0) {
                const QString rest = t.mid(slash + 1);
                if (!rest.startsWith(QStringLiteral("loop:"))) {
                    why = QStringLiteral("a line's ours is a curve's id or \"#ID/loop:NAME\" (a SectionCage's named loop).");
                    return false;
                }
                s.oursLoop = rest.mid(5).section(QLatin1Char(':'), 0, 0).toStdString();
            }
        }
        if (!s.oursId) {
            why = QStringLiteral("a line needs ours: a curve's id or \"#ID/loop:NAME\".");
            return false;
        }
        const QJsonValue rv = m.value(QStringLiteral("ref"));
        if (rv.isDouble()) s.refId = dn::ObjectId(rv.toDouble());
        else if (rv.isObject()) {
            s.refView = rv.toObject().value(QStringLiteral("view")).toString(QStringLiteral("side")).toStdString();
            s.refEdge = rv.toObject().value(QStringLiteral("edge")).toString().toStdString();
        } else if (rv.isString()) {
            s.refView = rv.toString().toStdString();
        }
        // card CAGE5: the target as 3D points (ref_points: [[x,y,z],...]) or traced on a placed image (target:
        // {"view": "side", "pixels": [[x,y],...]}); views: also compare flattened in these views
        for (const auto& pv : m.value(QStringLiteral("ref_points")).toArray()) {
            const QJsonArray a = pv.toArray();
            if (a.size() >= 3) s.refPoints.emplace_back(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
        }
        if (const QJsonObject t = m.value(QStringLiteral("target")).toObject(); !t.isEmpty()) {
            s.imageView = t.value(QStringLiteral("view")).toString(QStringLiteral("side")).toStdString();
            for (const auto& pv : t.value(QStringLiteral("pixels")).toArray()) {
                const QJsonArray a = pv.toArray();
                if (a.size() >= 2) s.refPixels.emplace_back(a[0].toDouble(), a[1].toDouble());
            }
            if (s.refPixels.size() < 2) {
                why = QStringLiteral("a line's target needs 2 pixels or more: {\"view\": \"side\", \"pixels\": [[x,y],...]} on the image placed for that view.");
                return false;
            }
        }
        for (const auto& vv : m.value(QStringLiteral("views")).toArray())
            if (vv.isString()) s.inViews.push_back(vv.toString().toStdString());
        q.lines.push_back(s);
    }
    q.turns = o.value(QStringLiteral("turns")).toBool(false);
    if (o.value(QStringLiteral("max_turns")).isDouble()) q.maxTurns = std::clamp(o.value(QStringLiteral("max_turns")).toInt(), 1, 40);
    // Card CAGE3: the turns' time limit (seconds, default 15), the reference's small parts left out (a share of its size,
    // default 0.03; 0 keeps them), and the structure drawing (with the reference's sections at drawing_stations, else at
    // its outline's turns).
    if (o.value(QStringLiteral("turns_seconds")).isDouble()) q.turnsSeconds = std::clamp(o.value(QStringLiteral("turns_seconds")).toDouble(), 1.0, 120.0);
    if (o.value(QStringLiteral("small_parts")).isDouble()) q.smallParts = std::clamp(o.value(QStringLiteral("small_parts")).toDouble(), 0.0, 0.3);
    q.drawing = o.value(QStringLiteral("drawing")).toBool(false);
    for (const auto& v : o.value(QStringLiteral("drawing_stations")).toArray())
        if (v.isDouble()) q.drawingStations.push_back(v.toDouble());
    if (const QJsonObject l = o.value(QStringLiteral("limits")).toObject(); !l.isEmpty()) {
        if (l.value(QStringLiteral("iou")).isDouble()) q.limits.iou = l.value(QStringLiteral("iou")).toDouble(), q.limits.iouWarn = q.limits.iou - 0.07;
        if (l.value(QStringLiteral("gap")).isDouble()) q.limits.gap = l.value(QStringLiteral("gap")).toDouble(), q.limits.gapWarn = 2 * q.limits.gap;
        if (l.value(QStringLiteral("landmark")).isDouble()) q.limits.landmark = l.value(QStringLiteral("landmark")).toDouble(), q.limits.landmarkWarn = 2 * q.limits.landmark;
        if (l.value(QStringLiteral("evenness")).isDouble()) q.limits.evenness = l.value(QStringLiteral("evenness")).toDouble(), q.limits.evennessWarn = q.limits.evenness - 0.2;
    }
    // regions: likeness.regions or the check's regions with a box
    QJsonArray regions = o.value(QStringLiteral("regions")).toArray();
    if (regions.isEmpty()) regions = req.value(QStringLiteral("regions")).toArray();
    for (const auto& v : regions) {
        const QJsonObject b = v.toObject().value(QStringLiteral("box")).toObject();
        const auto lo = point3(b.value(QStringLiteral("min"))), hi = point3(b.value(QStringLiteral("max")));
        if (lo && hi) q.regions.push_back({v.toObject().value(QStringLiteral("name")).toString().toStdString(), ON_BoundingBox(*lo, *hi)});
    }
    out = q;
    return true;
}

void loadImages(const QJsonObject& req, const std::vector<std::pair<QString, dn::ViewBitmap>>& bitmaps, dn::LikenessRequest& out, QStringList& notes,
                QString& why)
{
    const QJsonObject o = req.value(QStringLiteral("likeness")).toObject();
    const QJsonArray given = o.value(QStringLiteral("images")).toArray();
    for (const auto& v : given) {
        const QJsonObject m = v.toObject();
        dn::LikenessImage im;
        im.view = m.value(QStringLiteral("view")).toString(QStringLiteral("side")).toStdString();
        const QString path = m.value(QStringLiteral("path")).toString();
        const QString viewport = m.value(QStringLiteral("viewport")).toString();
        if (path.isEmpty() && !viewport.isEmpty()) {
            for (const auto& [title, b] : bitmaps)
                if (title.compare(viewport, Qt::CaseInsensitive) == 0) {
                    if (b.screen) {
                        why = QStringLiteral("the image in %1 is fixed to the screen, so it has no size in the model: place it with reference_image op=place view=%1 mode=plane path=%2 origin=[x, y, z] (its lower left corner) width=W (model units)")
                                  .arg(title, QString::fromStdString(b.path));
                        return;
                    }
                    im.plane = b.plane, im.width = b.width, im.height = b.height, im.path = b.path;
                }
            if (im.path.empty()) {
                why = QStringLiteral("no image placed in %1 (reference_image op=place view=%1 mode=plane).").arg(viewport);
                return;
            }
        } else {
            const auto origin = point3(m.value(QStringLiteral("origin")));
            const double width = m.value(QStringLiteral("width")).toDouble();
            if (path.isEmpty() || !origin || width <= 0) {
                why = QStringLiteral("each likeness image is {\"view\": \"side\", \"path\": \"/abs/file.png\", \"origin\": [x, y, z] (its lower left corner in the model), "
                                     "\"width\": W (model units)}, or {\"view\": \"side\", \"viewport\": \"Front\"} for the image placed there (mode=plane).");
                return;
            }
            im.path = path.toStdString();
            im.width = width;
            const QString plane = m.value(QStringLiteral("plane")).toString();
            // the plane the image lies on: by the view (side: across the length; top: z; front: along the length)
            const int L = out.lengthAxis >= 0 ? out.lengthAxis : 0;
            int depth = depthOf(QString::fromStdString(im.view), L);
            if (plane == u"xz") depth = 1;
            else if (plane == u"yz") depth = 0;
            else if (plane == u"xy") depth = 2;
            if (depth < 0) {
                why = QStringLiteral("likeness image view \"%1\": side, top, front or rear (or plane=\"xz\" / \"yz\" / \"xy\").").arg(QString::fromStdString(im.view));
                return;
            }
            ON_3dVector xa(0, 0, 0), ya(0, 0, 0);
            if (depth == 2) xa = ON_3dVector(1, 0, 0), ya = ON_3dVector(0, 1, 0);
            else if (depth == 1) xa = ON_3dVector(1, 0, 0), ya = ON_3dVector(0, 0, 1);
            else xa = ON_3dVector(0, 1, 0), ya = ON_3dVector(0, 0, 1);
            im.plane = ON_Plane(*origin, xa, ya);
        }
        QImage q(QString::fromStdString(im.path));
        if (q.isNull()) {
            why = QStringLiteral("%1 cannot be read as an image.").arg(QString::fromStdString(im.path));
            return;
        }
        im.image = rgbOf(q);
        if (im.height <= 0) im.height = im.width * q.height() / std::max(1, q.width());
        notes << QStringLiteral("image for %1: %2 (%3 x %4 model units)").arg(QString::fromStdString(im.view), QString::fromStdString(im.path)).arg(im.width).arg(im.height);
        out.images.push_back(std::move(im));
    }
    if (!given.isEmpty()) return;
    // the views' placed images, used when there is no reference mesh for a view
    if (!out.ref.empty()) return;
    for (const auto& [title, b] : bitmaps) {
        if (b.path.empty() || b.hidden) continue;
        if (b.screen) {
            notes << QStringLiteral("the image in %1 is fixed to the screen (no size in the model), not used: place it with reference_image op=place view=%1 mode=plane origin=[x, y, z] width=W").arg(title);
            continue;
        }
        QImage q(QString::fromStdString(b.path));
        if (q.isNull()) continue;
        dn::LikenessImage im;
        im.view = title.toStdString();
        im.plane = b.plane, im.width = b.width, im.height = b.height, im.path = b.path;
        im.image = rgbOf(q);
        notes << QStringLiteral("image placed in %1 used: %2").arg(title, QString::fromStdString(b.path));
        out.images.push_back(std::move(im));
    }
}

QJsonObject drawingPictures(const dn::LikenessResult& r, const QString& dir, bool inlined, int maxWidth)
{
    // Card CAGE3: the structure drawings, line art on white: per view (SW, side) ours on the left, the reference on the
    // right, the same scale. Outline black, sections grey with their centre cross in red, turn lines orange, the axis
    // dash-dot with the other drawing's stations as green ticks.
    QDir().mkpath(dir);
    const int L = r.drawings.front().lengthAxis, A = L == 0 ? 1 : 0;
    struct View {
        QString name;
        ON_3dVector right, up;
    };
    std::vector<View> views;
    {
        ON_3dVector v(0, 0, 0);
        v[A] = 1, v[L] = 1, v.z = -0.75;  // from the -across, -length side, above
        v.Unitize();
        ON_3dVector right = ON_CrossProduct(v, ON_3dVector(0, 0, 1));
        right.Unitize();
        ON_3dVector up = ON_CrossProduct(right, v);
        up.Unitize();
        views.push_back({QStringLiteral("SW"), right, up});
        ON_3dVector sr(0, 0, 0);
        sr[L] = 1;
        views.push_back({QStringLiteral("side"), sr, ON_3dVector(0, 0, 1)});
    }
    const int panelW = 640, pad = 24, head = 26;
    QJsonArray paths;
    std::vector<QImage> rows;
    for (const View& V : views) {
        auto pr = [&](const ON_3dPoint& p) { return QPointF(ON_3dVector(p) * V.right, -(ON_3dVector(p) * V.up)); };
        double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
        for (const auto& d : r.drawings)
            for (const auto& t : d.tris)
                for (const auto& p : t) {
                    const QPointF q = pr(p);
                    x0 = std::min(x0, q.x()), x1 = std::max(x1, q.x()), y0 = std::min(y0, q.y()), y1 = std::max(y1, q.y());
                }
        if (x1 <= x0 || y1 <= y0) continue;
        const double sc = (panelW - 2 * pad) / (x1 - x0);
        const int panelH = int((y1 - y0) * sc) + 2 * pad + head;
        QImage row(panelW * int(r.drawings.size()), panelH, QImage::Format_RGB32);
        row.fill(Qt::white);
        QPainter p(&row);
        for (size_t di = 0; di < r.drawings.size(); ++di) {
            const auto& d = r.drawings[di];
            const double ox = double(di) * panelW;
            auto px = [&](const ON_3dPoint& q) {
                const QPointF a = pr(q);
                return QPointF(ox + pad + (a.x() - x0) * sc, head + pad + (a.y() - y0) * sc);
            };
            // the outline: the surface filled on a mask, its border pixels
            QImage mask(panelW, panelH, QImage::Format_Grayscale8);
            mask.fill(0);
            {
                QPainter mp(&mask);
                mp.setPen(Qt::NoPen);
                mp.setBrush(Qt::white);
                for (const auto& t : d.tris) {
                    QPointF tri[3];
                    for (int k = 0; k < 3; ++k) tri[k] = px(t[size_t(k)]) - QPointF(ox, 0);
                    mp.drawPolygon(tri, 3);
                }
            }
            for (int y = 1; y + 1 < panelH; ++y)
                for (int x = 1; x + 1 < panelW; ++x) {
                    const auto in = [&](int i, int j) { return mask.constScanLine(j)[i] > 0; };
                    if (in(x, y) && (!in(x - 1, y) || !in(x + 1, y) || !in(x, y - 1) || !in(x, y + 1))) row.setPixelColor(int(ox) + x, y, QColor(15, 15, 15));
                }
            p.setRenderHint(QPainter::Antialiasing);
            // the axis, dash-dot, with the other drawing's stations as ticks
            p.setPen(QPen(QColor(60, 60, 60), 1.0, Qt::DashDotLine));
            p.drawLine(px(d.axis0), px(d.axis1));
            p.setPen(QPen(QColor(26, 138, 58), 2.0));
            for (double a : d.otherStations) {
                ON_3dPoint q = d.axis0;
                q[L] = a;
                const QPointF c = px(q);
                p.drawLine(c + QPointF(0, -7), c + QPointF(0, 7));
            }
            // the sections (hidden sides too) and their centre crosses
            QFont small = p.font();
            small.setPixelSize(11);
            p.setFont(small);
            for (size_t si = 0; si < d.sections.size(); ++si) {
                const auto& s = d.sections[si];
                p.setPen(QPen(QColor(70, 90, 120), 1.1));
                for (const auto& loop : s.loops) {
                    QPainterPath path;
                    for (size_t i = 0; i < loop.size(); ++i) {
                        if (i == 0) path.moveTo(px(loop[i]));
                        else path.lineTo(px(loop[i]));
                    }
                    p.drawPath(path);
                }
                if (s.loops.empty()) continue;
                const int U = 2, C = A;
                ON_3dPoint a0 = s.centre, a1 = s.centre, u0 = s.centre, u1 = s.centre;
                a0[C] -= s.across, a1[C] += s.across, u0[U] -= s.up, u1[U] += s.up;
                p.setPen(QPen(QColor(205, 40, 40), 0.9, Qt::DashLine));
                p.drawLine(px(a0), px(a1));
                p.drawLine(px(u0), px(u1));
                p.setPen(QColor(205, 40, 40));
                p.drawText(px(u1) + QPointF(-4, -4), QString::number(si));
            }
            // the turn lines
            p.setPen(QPen(QColor(240, 130, 0), 2.0));
            for (const auto& tl : d.turnLines) {
                QPainterPath path;
                for (size_t i = 0; i < tl.size(); ++i) {
                    if (i == 0) path.moveTo(px(tl[i]));
                    else path.lineTo(px(tl[i]));
                }
                p.drawPath(path);
            }
            QFont bold = p.font();
            bold.setPixelSize(14);
            bold.setBold(true);
            p.setFont(bold);
            p.setPen(QColor(15, 15, 15));
            p.drawText(QPointF(ox + 8, 18), QStringLiteral("%1, %2: %3 sections").arg(QString::fromStdString(d.who), V.name).arg(d.sections.size()));
            if (di > 0) {
                p.setPen(QPen(QColor(200, 200, 200), 1));
                p.drawLine(QPointF(ox, 0), QPointF(ox, panelH));
            }
        }
        p.end();
        const QString path = QDir(dir).filePath(QStringLiteral("likeness_drawing_%1.png").arg(V.name.toLower()));
        row.save(path, "PNG");
        paths.append(path);
        rows.push_back(row);
    }
    QJsonObject out;
    out["drawing_pictures"] = paths;
    // the stations' reasons, as text
    QJsonArray why;
    for (const auto& d : r.drawings)
        for (size_t si = 0; si < d.sections.size(); ++si)
            why.append(QStringLiteral("%1 %2 at %3: %4").arg(QString::fromStdString(d.who)).arg(si).arg(d.sections[si].at, 0, 'f', 0).arg(QString::fromStdString(d.sections[si].why)));
    out["drawing_sections"] = why;
    if (rows.empty()) return out;
    int W = 0, H = 0;
    for (const auto& s : rows) W = std::max(W, s.width()), H += s.height() + 6;
    const int legend = 22;
    QImage all(W, H + legend, QImage::Format_RGB32);
    all.fill(Qt::white);
    {
        QPainter p(&all);
        int y = 0;
        for (const auto& s : rows) p.drawImage(0, y, s), y += s.height() + 6;
        QFont small = p.font();
        small.setPixelSize(12);
        p.setFont(small);
        p.setPen(QColor(15, 15, 15));
        p.drawText(QPointF(8, y + 14), QStringLiteral("black outline; grey sections with red centre crosses (numbered); orange turn lines; dash-dot axis, green ticks: the other's stations"));
    }
    if (all.width() > maxWidth) all = all.scaledToWidth(maxWidth, Qt::SmoothTransformation);
    const QString path = QDir(dir).filePath(QStringLiteral("likeness_drawing.png"));
    all.save(path, "PNG");
    out["drawing"] = path;
    if (inlined) {
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        all.save(&buf, "PNG");
        out["drawing_png"] = QString::fromLatin1(png.toBase64());
    }
    return out;
}

QJsonObject pictures(const dn::LikenessResult& r, const QString& dir, bool inlined, int maxWidth)
{
    QDir().mkpath(dir);
    QJsonArray paths;
    std::vector<QImage> shots;
    const QColor both(205, 205, 205), over(224, 64, 42), under(47, 111, 222), ink(20, 20, 20), turnRef(26, 138, 58), turnExtra(240, 140, 0);
    for (const auto& V : r.views) {
        if (!V.ok) continue;
        const double scale = std::max(1.0, std::min(3.0, 900.0 / std::max(V.w, V.h)));
        const int W = int(V.w * scale), H = int(V.h * scale);
        const int band = 30 + 18 * int(std::min<size_t>(V.gaps.size(), 4) + 1);
        QImage img(W, H + band, QImage::Format_RGB32);
        img.fill(Qt::white);
        // fills
        QImage fill(V.w, V.h, QImage::Format_RGB32);
        for (int j = 0; j < V.h; ++j)
            for (int i = 0; i < V.w; ++i) {
                const size_t k = size_t(j) * size_t(V.w) + size_t(i);
                const bool o = V.oursMask[k], f = V.refMask[k];
                fill.setPixelColor(i, j, o && f ? both : o ? over : f ? under : QColor(Qt::white));
            }
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.drawImage(QRect(0, band, W, H), fill);
        // ours' outline: the mask's border pixels
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        for (int j = 0; j < V.h; ++j)
            for (int i = 0; i < V.w; ++i) {
                const size_t k = size_t(j) * size_t(V.w) + size_t(i);
                if (!V.oursMask[k]) continue;
                const bool edge = i == 0 || j == 0 || i + 1 == V.w || j + 1 == V.h || !V.oursMask[k - 1] || !V.oursMask[k + 1] ||
                                  !V.oursMask[k - size_t(V.w)] || !V.oursMask[k + size_t(V.w)];
                if (edge) p.drawRect(QRectF(i * scale, band + j * scale, std::max(1.0, scale * 0.8), std::max(1.0, scale * 0.8)));
            }
        auto px = [&](double u, double v) {
            const ON_2dPoint q = V.toPixel(u, v);
            return QPointF(q.x * scale, band + q.y * scale);
        };
        auto uvOf = [&](const ON_3dPoint& q) { return std::make_pair(V.uSign * q[V.uAxis], V.vSign * q[V.vAxis]); };
        // turns: the reference's (green, numbered by status), ours' extra (orange)
        QFont small = p.font();
        small.setPixelSize(12);
        p.setFont(small);
        auto drawTurn = [&](const dn::TurnInfo& t, const QColor& c, const QString& label) {
            if (t.points.size() < 2) return;
            QPainterPath path;
            for (size_t i = 0; i < t.points.size(); ++i) {
                const auto [u, v] = uvOf(t.points[i]);
                if (i == 0) path.moveTo(px(u, v));
                else path.lineTo(px(u, v));
            }
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(c, 2.2));
            p.drawPath(path);
            const auto [u, v] = uvOf(t.centre);
            p.setPen(c);
            p.drawText(px(u, v) + QPointF(4, -4), label);
        };
        for (const auto& m : r.turnMatches)
            if (m.ref.view == V.name || r.turnMatches.size() <= 6) drawTurn(m.ref, turnRef, QString::fromStdString(m.ref.name.substr(5)) + QStringLiteral(" ") + QString::fromStdString(m.status));
        for (const auto& t : r.extraTurns)
            if (t.view == V.name) drawTurn(t, turnExtra, QStringLiteral("extra"));
        // gap numbers
        QFont bold = p.font();
        bold.setPixelSize(14);
        bold.setBold(true);
        p.setFont(bold);
        for (size_t g = 0; g < V.gaps.size() && g < 4; ++g) {
            const QPointF c = px(V.gaps[g].where.x, V.gaps[g].where.y);
            p.setPen(QPen(ink, 1.5));
            p.setBrush(Qt::white);
            p.drawEllipse(c, 10, 10);
            p.drawText(QRectF(c.x() - 10, c.y() - 10, 20, 20), Qt::AlignCenter, QString::number(g + 1));
        }
        // the band: title and the gaps
        p.setPen(ink);
        p.setFont(bold);
        p.drawText(QPointF(8, 20), QStringLiteral("%1 (%2 right, %3 up)  overlap %4   red: ours outside  blue: missing  grey: both")
                                         .arg(QString::fromStdString(V.name), QString::fromStdString(V.uWord), QString::fromStdString(V.vWord))
                                         .arg(V.iou, 0, 'f', 3));
        p.setFont(small);
        int y = 40;
        for (size_t g = 0; g < V.gaps.size() && g < 4; ++g) {
            const auto& G = V.gaps[g];
            p.drawText(QPointF(8, y), QStringLiteral("%1  %2 %3-%4 %: ours %5 by %6 (%7 %)%8")
                                          .arg(g + 1)
                                          .arg(QString::fromStdString(G.edge))
                                          .arg(100 * G.fromShare, 0, 'f', 0)
                                          .arg(100 * G.toShare, 0, 'f', 0)
                                          .arg(G.over ? QStringLiteral("over") : QStringLiteral("short"))
                                          .arg(G.maxGap, 0, 'g', 3)
                                          .arg(100 * G.share, 0, 'f', 1)
                                          .arg(G.region.empty() ? QString() : QStringLiteral(", ") + QString::fromStdString(G.region)));
            y += 18;
        }
        if (!r.turnMatches.empty()) p.drawText(QPointF(8, y), QStringLiteral("green: the reference's turns (number, status); orange: turns only ours has"));
        p.end();
        const QString path = QDir(dir).filePath(QStringLiteral("likeness_%1.png").arg(QString::fromStdString(V.name)));
        img.save(path, "PNG");
        paths.append(path);
        shots.push_back(img);
    }
    QJsonObject out;
    out["pictures"] = paths;
    if (!r.drawings.empty()) {
        const QJsonObject d = drawingPictures(r, dir, inlined, maxWidth);
        for (auto it = d.begin(); it != d.end(); ++it) out[it.key()] = it.value();
    }
    if (shots.empty()) return out;
    int W = 0, H = 0;
    for (const auto& s : shots) W = std::max(W, s.width()), H += s.height() + 6;
    QImage all(W, H, QImage::Format_RGB32);
    all.fill(Qt::white);
    {
        QPainter p(&all);
        int y = 0;
        for (const auto& s : shots) p.drawImage(0, y, s), y += s.height() + 6;
    }
    if (all.width() > maxWidth) all = all.scaledToWidth(maxWidth, Qt::SmoothTransformation);
    const QString path = QDir(dir).filePath(QStringLiteral("likeness.png"));
    all.save(path, "PNG");
    out["picture"] = path;
    if (inlined) {
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        all.save(&buf, "PNG");
        out["picture_png"] = QString::fromLatin1(png.toBase64());
    }
    return out;
}

}  // namespace dnmcp::likeness
