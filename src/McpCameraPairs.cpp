// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "McpCameraPairs.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include <QImageReader>
#include <QJsonArray>
#include <QStringList>

#include "core/CameraFromPoints.h"

namespace dnmcp::logic {

const char* const kCameraPairsText =
    " Card 39Z: op=camera pairs=[{\"point\": [x, y, z], \"pixel\": [px, py]}, ...] solves the photo's camera from model points and "
    "the pixels where the photo shows them (from its top left), for objects with no straight lines or circles: 4 or more "
    "pairs (6 or more spread over the object's depth are better; lens= fixes the lens and 3 are enough), image_size=[w, h] "
    "or path=. The answer: eye, target, lens, roll, the photo's view angles and each pair's miss in pixels (RMS and the "
    "worst: a large one is a misread pixel or point). The lens is the viewport's: with the photo fitted in the view (op=place, "
    "fixed to the screen), the view's focal length in pixels is lens / 24 x the view's shorter side. Put on the view "
    "(view=, default Perspective) unless set=false.";

namespace {

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}

QString num(double v, int digits = 1) { return QString::number(v, 'f', digits); }
QString p3(const ON_3dPoint& p) { return QStringLiteral("[%1, %2, %3]").arg(num(p.x), num(p.y), num(p.z)); }

}  // namespace

QJsonObject cameraFromPairs(const std::function<QJsonObject(const QJsonObject&)>& ask, const QJsonObject& a)
{
    const QString usage = QStringLiteral(
        "Give pairs=[{\"point\": [x, y, z], \"pixel\": [px, py]}, ...] (4 or more; a pair may also be [[x, y, z], [px, py]]) and "
        "image_size=[width, height] (or path= the photo). Nothing was done.");
    std::vector<ON_3dPoint> pts;
    std::vector<ON_2dPoint> px;
    const QJsonArray pairs = a.value(QStringLiteral("pairs")).toArray();
    for (int i = 0; i < pairs.size(); ++i) {
        QJsonArray p, q;
        if (pairs[i].isObject()) {
            p = pairs[i].toObject().value(QStringLiteral("point")).toArray();
            q = pairs[i].toObject().value(QStringLiteral("pixel")).toArray();
        } else if (pairs[i].toArray().size() == 2) {
            p = pairs[i].toArray().at(0).toArray();
            q = pairs[i].toArray().at(1).toArray();
        }
        if (p.size() != 3 || q.size() != 2)
            return textResult(QStringLiteral("op=camera: pair %1 is not {\"point\": [x, y, z], \"pixel\": [px, py]}. ").arg(i + 1) + usage, true);
        pts.emplace_back(p[0].toDouble(), p[1].toDouble(), p[2].toDouble());
        px.emplace_back(q[0].toDouble(), q[1].toDouble());
    }
    double w = 0, h = 0;
    const QJsonArray size = a.value(QStringLiteral("image_size")).toArray();
    if (size.size() == 2) {
        w = size[0].toDouble(), h = size[1].toDouble();
    } else if (const QString path = a.value(QStringLiteral("path")).toString(); !path.isEmpty()) {
        const QSize s = QImageReader(path).size();
        w = s.width(), h = s.height();
        if (!(w > 0)) return textResult(QStringLiteral("op=camera: the photo %1 could not be read. ").arg(path) + usage, true);
    }
    if (!(w > 0) || !(h > 0)) return textResult(QStringLiteral("op=camera: the photo's size is missing. ") + usage, true);
    const QString view = a.value(QStringLiteral("view")).toString(QStringLiteral("Perspective"));
    const QJsonObject cam = ask({{"cmd", "view"}, {"name", view}, {"action", "camera"}});
    if (!cam.value(QStringLiteral("ok")).toBool()) return textResult(cam.value(QStringLiteral("error")).toString(QStringLiteral("refused")), true);
    const QJsonArray vsize = cam.value(QStringLiteral("size")).toArray();
    const double vw = vsize.at(0).toDouble(), vh = vsize.at(1).toDouble();
    std::optional<double> lens;
    if (a.value(QStringLiteral("lens")).isDouble()) lens = a.value(QStringLiteral("lens")).toDouble();
    const dn::PointPairCamera c = dn::cameraFromPointPairs(pts, px, w, h, vw, vh, lens);
    if (!c.ok) return textResult(QStringLiteral("op=camera pairs: %1. Nothing was done.").arg(QString::fromStdString(c.why)), true);
    QStringList lines;
    lines << QStringLiteral("camera from %1 point pairs: eye %2, target %3, lens %4 mm%5 (in %6, %7 x %8 px, the photo fitted), roll %9 deg")
                 .arg(pts.size())
                 .arg(p3(c.eye), p3(c.target), num(c.lens, 1), lens ? QStringLiteral(" (as given)") : QString(), view)
                 .arg(int(vw))
                 .arg(int(vh))
                 .arg(num(c.roll, 2));
    lines << QStringLiteral("the photo spans %1 deg across and %2 deg up (focal %3 px of the photo); direction [%4, %5, %6]")
                 .arg(num(c.angleWide, 1), num(c.angleHigh, 1), num(c.focal, 0), num(c.direction.x, 3), num(c.direction.y, 3), num(c.direction.z, 3));
    QStringList misses;
    for (double m : c.misses) misses << num(m, 1);
    lines << QStringLiteral("miss: RMS %1 px, worst %2 px at pair %3 (each: %4)")
                 .arg(num(c.rms, 2), num(c.worst, 1))
                 .arg(c.worstPair + 1)
                 .arg(misses.join(QStringLiteral(", ")));
    const double diag = std::hypot(w, h);
    if (c.worst > 0.02 * diag)
        lines << QStringLiteral("WARNING: pair %1 misses by %2 px (%3% of the photo's diagonal): its pixel or its point is probably misread; "
                                "check it or leave it out")
                     .arg(c.worstPair + 1)
                     .arg(num(c.worst, 0))
                     .arg(num(100 * c.worst / diag, 1));
    lines << QStringLiteral("lens is the viewport's: its focal length in pixels is lens / 24 x the view's shorter side (%1 px here), the "
                            "photo fitted in the view drawn at %2 x its size")
                 .arg(int(std::min(vw, vh)))
                 .arg(num(dn::lensForPhotoFocal(1.0, w, h, vw, vh) * std::min(vw, vh) / 24.0, 3));
    if (!a.value(QStringLiteral("set")).toBool(true)) {
        lines << QStringLiteral("Not put on the view (set=false): set_camera eye=%1 target=%2 lens=%3 roll=%4 puts it.")
                     .arg(p3(c.eye), p3(c.target), num(c.lens, 1), num(c.roll, 2));
        return textResult(lines.join(QLatin1Char('\n')));
    }
    const QJsonObject req{{"cmd", "view"}, {"name", view}, {"action", "camera"}, {"eye", QJsonArray{c.eye.x, c.eye.y, c.eye.z}},
                          {"target", QJsonArray{c.target.x, c.target.y, c.target.z}}, {"lens", c.lens}, {"twopoint", false}, {"roll", c.roll}};
    const QJsonObject set = ask(req);
    if (!set.value(QStringLiteral("ok")).toBool())
        return textResult(lines.join(QLatin1Char('\n')) + QStringLiteral("\n") + set.value(QStringLiteral("error")).toString(), true);
    lines << QStringLiteral("%1's camera set (reference_image op=overlay shows the photo over the model; set_camera fine-tunes it)").arg(view);
    return textResult(lines.join(QLatin1Char('\n')));
}

}  // namespace dnmcp::logic
