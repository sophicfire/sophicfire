// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The control channel's requests (docs/commands/control_channel.md): what an AI client can see and do in this window.
// Every action goes the way a person's would: mouse and key events on the same widgets, so greyed buttons, focus and
// snaps behave as they do for the user.
#include <cmath>  // card UNDO1
#include <QAction>
#include <QScopedValueRollback>
#include <QApplication>
#include <QBuffer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QPlainTextEdit>
#include <QStackedWidget>
#include <QSizeGrip>
#include <QStatusBar>
#include <QTextEdit>
#include <QTabBar>
#include <QToolButton>
#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QListWidget>
#include <QRadioButton>
#include <QSlider>
#include <QSpinBox>

#include "core/File3dm.h"
#include "McpLikeness.h"  // card LIKE
#include "McpStructure.h"  // card 39L
#include "CommandButton.h"
#include "McpBuilding.h"  // card 35C: check's building requirements
#include "McpComponents.h"  // card 50D: describe_component with the document
#include "McpSculpt.h"  // card SCULPT-AI-A: the last SculptStroke's report
#include "ControlServer.h"
#include "MainWindow.h"
#include "McpPartsFilters.h"  // card 39H3
#include "Language.h"
#include "StatusBarFit.h"
#include "PlaceholderIcon.h"  // the AI row's artwork (ui)
#include "core/ObjectDesign.h"  // batch 32C
#include "core/arch/ArchObject.h"  // card 35A
#include "core/MeshSubDParts.h"
#include "core/ClippingPlane.h"  // card 44G
#include "core/LayerNames.h"
#include "core/Blocks.h"  // card 39M2d
#include "core/ModelCheck.h"
#include "core/Features.h"  // batch 32B
#include "core/ObjectInfo.h"
#include "core/LiveParams.h"  // card 62F: get_scene says what is live
#include "core/Modifiers.h"
#include "core/Cloner.h"
#include "core/Fields.h"
#include "core/Cage.h"
#include "core/Units.h"
#include "core/PartsByIndex.h"

#include <QWheelEvent>

#include <algorithm>
#include <unordered_map>

#include <QTimer>
#include <QPointer>

#include <QShortcut>
#include "ViewportWidget.h"
#ifdef DNURBS_HAS_SPARKLE
#include "UpdateCheck.h"  // card RELEASE
#endif

#include <QtGui/private/qguiapplication_p.h>

// Card 48D (MainWindowCamera.cpp): the last compose= the camera request set.
QJsonObject& mcpLastCompose();

namespace {

// Card 44G (42C's B10): a clipping plane told plainly to an AI client: where it is, which way its normal points (the side
// it cuts away) and which side it keeps, by compass direction; Flip keeps the other side.
QJsonObject clippingPlaneJson(const ON_ClippingPlaneSurface& cp)
{
    const ON_Plane& pl = cp.m_clipping_plane.m_plane;
    ON_3dVector n = pl.zaxis;
    n.Unitize();
    auto side = [](const ON_3dVector& v) {
        const double ax = std::abs(v.x), ay = std::abs(v.y), az = std::abs(v.z);
        QString s;
        if (ax >= ay && ax >= az) s = v.x > 0 ? QStringLiteral("+x (east)") : QStringLiteral("-x (west)");
        else if (ay >= az) s = v.y > 0 ? QStringLiteral("+y (north)") : QStringLiteral("-y (south)");
        else s = v.z > 0 ? QStringLiteral("+z (up)") : QStringLiteral("-z (down)");
        return s;
    };
    const ON_3dPoint o = pl.origin;
    return {{"origin", QJsonArray{o.x, o.y, o.z}},
            {"normal", QJsonArray{n.x, n.y, n.z}},
            {"cuts_away", QStringLiteral("the side its normal points to: %1").arg(side(n))},
            {"keeps", QStringLiteral("the side its normal points away from: %1").arg(side(-n))},
            {"hint", QStringLiteral("In the views it is on in, everything on the normal's side is hidden. diagram view=section looks along the normal into "
                                    "the kept side. To keep the other side: select it and run Flip (the rectangle stays where it is).")}};
}

}  // namespace

namespace {
// Batch 27C (docs/commands/mcp_ai_modeling.md): `run` requests counted, so an MCP client tells one run's outcome from the
// last one's.
int g_runsStarted = 0;
}  // namespace

namespace {

QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }
QJsonObject done(QJsonObject o = {})
{
    o["ok"] = true;
    return o;
}

// The core's object details (core/ObjectInfo.h) as JSON.
QJsonObject jsonOf(const dn::Info& info) { return QJsonDocument::fromJson(QByteArray::fromStdString(info.json())).object(); }

// Batch 31B (docs/commands/ai_native_plan_check.md): the check tool's arguments as the core's request; `why` set when
// one cannot be read. Messages are for the AI client (not translated).
dn::CheckRequest checkRequestOf(const QJsonObject& req, QString& why)
{
    dn::CheckRequest q;
    auto ids = [&](const char* key, std::vector<dn::ObjectId>& into) {
        const QJsonValue v = req.value(QLatin1String(key));
        const QJsonArray list = v.isArray() ? v.toArray() : v.isDouble() ? QJsonArray{v} : QJsonArray{};
        for (const auto& x : list) into.push_back(dn::ObjectId(x.toDouble()));
    };
    ids("ids", q.ids);
    if (req.value(QStringLiteral("id")).isDouble()) q.ids.insert(q.ids.begin(), dn::ObjectId(req.value(QStringLiteral("id")).toDouble()));
    ids("against", q.against);
    const QJsonValue checks = req.value(QStringLiteral("checks"));
    for (const auto& c : checks.isArray() ? checks.toArray() : checks.isString() ? QJsonArray{checks} : QJsonArray{})
        for (const QString& part : c.toString().split(QLatin1Char(','), Qt::SkipEmptyParts)) q.checks.push_back(part.trimmed().toStdString());
    auto number = [&](const QJsonObject& o, const char* key) -> std::optional<double> {
        const QJsonValue v = o.value(QLatin1String(key));
        if (v.isDouble()) return v.toDouble();
        if (!v.isUndefined() && !v.isNull()) why = QStringLiteral("%1 is a number.").arg(QLatin1String(key));  // i18n: as is (for the AI client)
        return std::nullopt;
    };
    auto vec = [&](const QJsonObject& o, const char* key) -> std::optional<ON_3dPoint> {
        const QJsonValue v = o.value(QLatin1String(key));
        if (v.isUndefined() || v.isNull()) return std::nullopt;
        const QJsonArray a = v.toArray();
        if (a.size() != 3 || !a[0].isDouble() || !a[1].isDouble() || !a[2].isDouble()) {
            why = QStringLiteral("%1 is three numbers: [x, y, z].").arg(QLatin1String(key));  // i18n: as is (for the AI client)
            return std::nullopt;
        }
        return ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
    };
    q.clearance = number(req, "clearance");
    q.minWall = number(req, "min_wall");
    q.tol = number(req, "tol");
    // Batch 34A (docs/commands/ai_freeform.md): the surface-quality checks' requirements.
    if (const QJsonValue l = req.value(QStringLiteral("level")); l.isString()) q.level = l.toString().toStdString();
    else if (!l.isUndefined() && !l.isNull()) why = QStringLiteral("level is \"G0\", \"G1\" or \"G2\".");  // i18n: as is (for the AI client)
    q.angleTol = number(req, "angle_tol");
    q.curvatureTol = number(req, "curvature_tol");
    if (const auto d = vec(req, "direction")) q.direction = ON_3dVector(d->x, d->y, d->z);
    q.minDraft = number(req, "min_draft");
    q.minRadius = number(req, "min_radius");
    q.building = dnmcp::building::requirementsOf(req.value(QStringLiteral("building")), why);  // card 35C
    // Card 61A: check style_fit's style (a name, JSON text or an object), its kind and a mix.
    if (const QJsonValue sv = req.value(QStringLiteral("style")); sv.isString() || sv.isObject())
        q.style = sv.isObject() ? QJsonDocument(sv.toObject()).toJson(QJsonDocument::Compact).toStdString() : sv.toString().toStdString();
    q.styleKind = req.value(QStringLiteral("kind")).toString().toStdString();
    q.styleMix = req.value(QStringLiteral("mix")).toString().toStdString();
    q.process = req.value(QStringLiteral("process")).toString().toStdString();  // card 66E: jewelry_ready's process
    // Card 59E-2: check curved's limits, curved={"max_slope": "1:12", "min_headroom": 2200, ...}.
    if (const QJsonValue cv = req.value(QStringLiteral("curved")); cv.isObject()) {
        dn::CurvedLimits c;
        const QJsonObject co = cv.toObject();
        static const QStringList keys = {QStringLiteral("min_radius"), QStringLiteral("max_inflections"), QStringLiteral("panel"), QStringLiteral("bend_limit"),
                                         QStringLiteral("max_folded"), QStringLiteral("min_headroom"), QStringLiteral("max_low"), QStringLiteral("storey_height"),
                                         QStringLiteral("max_slope"), QStringLiteral("walkable")};
        for (auto it = co.begin(); it != co.end(); ++it)
            if (!keys.contains(it.key())) why = QStringLiteral("curved has no \"%1\" (its limits: %2).").arg(it.key(), keys.join(QStringLiteral(", ")));  // i18n: as is (for the AI client)
        auto n = [&](const char* k) -> std::optional<double> {
            const QJsonValue v = co.value(QLatin1String(k));
            if (v.isDouble()) return v.toDouble();
            if (!v.isUndefined() && !v.isNull()) why = QStringLiteral("curved %1 is a number.").arg(QLatin1String(k));  // i18n: as is (for the AI client)
            return std::nullopt;
        };
        c.minRadius = n("min_radius"), c.panel = n("panel"), c.bendLimit = n("bend_limit"), c.maxFolded = n("max_folded");
        c.minHeadroom = n("min_headroom"), c.maxLow = n("max_low"), c.storeyHeight = n("storey_height");
        if (const auto m = n("max_inflections")) c.maxInflections = int(*m);
        if (const QJsonValue s = co.value(QStringLiteral("max_slope")); s.isString()) {
            const QStringList ab = s.toString().split(QLatin1Char(':'));
            if (ab.size() == 2 && ab[0].toDouble() > 0 && ab[1].toDouble() > 0) c.maxSlope = ab[0].toDouble() / ab[1].toDouble();
            else why = QStringLiteral("curved max_slope is a rise over run (0.083) or \"1:12\".");  // i18n: as is (for the AI client)
        } else {
            c.maxSlope = n("max_slope");
        }
        if (const QJsonValue w = co.value(QStringLiteral("walkable")); w.isBool()) c.walkable = w.toBool();
        q.curved = c;
    } else if (!cv.isUndefined() && !cv.isNull()) {
        why = QStringLiteral("curved is an object of limits: {\"max_slope\": \"1:12\", \"min_headroom\": 2200, \"panel\": 1500, ...}.");  // i18n: as is (for the AI client)
    }
    // Card BASE-B (docs/commands/base_surface.md): check base_surface's limits, base_surface={"loops": [[edge ids], ...],
    // "openings_allowed": 2, "budget": 400, "max_wobbles": 2, "mirror": "y" | "none"} (true: the defaults).
    if (const QJsonValue bv = req.value(QStringLiteral("base_surface")); bv.isObject() || bv.isBool()) {
        dn::BaseSurfaceLimits b;
        const QJsonObject bo = bv.toObject();
        static const QStringList keys = {QStringLiteral("loops"), QStringLiteral("openings_allowed"), QStringLiteral("budget"), QStringLiteral("max_wobbles"),
                                         QStringLiteral("mirror"), QStringLiteral("density")};
        for (auto it = bo.begin(); it != bo.end(); ++it)
            if (!keys.contains(it.key())) why = QStringLiteral("base_surface has no \"%1\" (it takes %2).").arg(it.key(), keys.join(QStringLiteral(", ")));  // i18n: as is (for the AI client)
        for (const auto& l : bo.value(QStringLiteral("loops")).toArray()) {
            std::vector<unsigned> ids;
            for (const auto& e : l.toArray()) ids.push_back(unsigned(e.toDouble()));
            if (!ids.empty()) b.loops.push_back(std::move(ids));
        }
        if (const QJsonValue v = bo.value(QStringLiteral("openings_allowed")); v.isDouble()) b.openingsAllowed = v.toInt();
        if (const QJsonValue v = bo.value(QStringLiteral("budget")); v.isDouble()) b.budget = v.toInt();
        if (const QJsonValue v = bo.value(QStringLiteral("max_wobbles")); v.isDouble()) b.maxWobbles = v.toInt();
        if (const QJsonValue v = bo.value(QStringLiteral("mirror")); v.isString()) {
            const QString a = v.toString().trimmed().toLower();
            b.mirrorAxis = a == u"x" ? 0 : a == u"y" ? 1 : a == u"z" ? 2 : a == u"none" ? -1 : -2;
        }
        // Card CAGE4: the density row's thresholds: {"coarse": 25, "good": [8, 20], "dense": 3, "grading": 1.5, "tiny": 0.012,
        // "length_axis": "y"} (degrees per span; a face size step; a share of the diagonal).
        if (const QJsonValue dv = bo.value(QStringLiteral("density")); dv.isObject()) {
            const QJsonObject d = dv.toObject();
            static const QStringList dkeys = {QStringLiteral("coarse"), QStringLiteral("good"), QStringLiteral("dense"), QStringLiteral("grading"), QStringLiteral("tiny"),
                                              QStringLiteral("region_share"), QStringLiteral("length_axis")};
            for (auto it = d.begin(); it != d.end(); ++it)
                if (!dkeys.contains(it.key())) why = QStringLiteral("base_surface density has no \"%1\" (it takes %2).").arg(it.key(), dkeys.join(QStringLiteral(", ")));  // i18n: as is (for the AI client)
            if (const QJsonValue v = d.value(QStringLiteral("coarse")); v.isDouble()) b.density.coarseDeg = v.toDouble();
            if (const QJsonValue v = d.value(QStringLiteral("dense")); v.isDouble()) b.density.denseDeg = v.toDouble();
            if (const QJsonValue v = d.value(QStringLiteral("grading")); v.isDouble()) b.density.grading = v.toDouble();
            if (const QJsonValue v = d.value(QStringLiteral("tiny")); v.isDouble()) b.density.tinyShare = v.toDouble();
            if (const QJsonValue v = d.value(QStringLiteral("region_share")); v.isDouble()) b.density.regionShare = v.toDouble();
            if (const QJsonArray g = d.value(QStringLiteral("good")).toArray(); g.size() == 2) b.density.goodLo = g[0].toDouble(), b.density.goodHi = g[1].toDouble();
            if (const QJsonValue v = d.value(QStringLiteral("length_axis")); v.isString()) {
                const QString a = v.toString().trimmed().toLower();
                b.density.lengthAxis = a == u"x" ? 0 : a == u"y" ? 1 : a == u"z" ? 2 : -1;
            }
        } else if (!dv.isUndefined() && !dv.isNull()) {
            why = QStringLiteral("base_surface density is an object: {\"coarse\": 25, \"good\": [8, 20], \"dense\": 3, \"grading\": 1.5, \"tiny\": 0.012}.");  // i18n: as is (for the AI client)
        }
        q.baseSurface = b;
    } else if (!bv.isUndefined() && !bv.isNull()) {
        why = QStringLiteral("base_surface is an object of limits: {\"loops\": [[12, 13, 14]], \"openings_allowed\": 2, \"budget\": 400, \"max_wobbles\": 2, \"mirror\": \"y\"}.");  // i18n: as is (for the AI client)
    }
    if (const auto m = number(req, "max_inflections")) q.maxInflections = int(*m);
    if (const auto m = number(req, "max_inflections_total")) q.maxInflectionsTotal = int(*m);  // card 37E
    q.maxDeviation = number(req, "max_deviation");
    q.together = req.value(QStringLiteral("together")).toBool();  // card 39Z: deviation with the ids taken together
    q.cell = number(req, "cell");  // card SCULPT-AI-D: volume_diff's cell size
    // Card FIT-C (docs/commands/fit_to_reference.md): deviation for fitting: way, half, regions.
    if (const QJsonValue w = req.value(QStringLiteral("way")); w.isString()) q.fitWay = w.toString().trimmed().toLower().toStdString();
    if (const QJsonValue h = req.value(QStringLiteral("half")); !h.isUndefined() && !h.isNull()) {
        auto axisOf = [&](QString a) {
            a = a.trimmed().toLower();
            int side = 0;
            if (a.startsWith(QLatin1Char('+'))) side = 1, a = a.mid(1);
            else if (a.startsWith(QLatin1Char('-'))) side = -1, a = a.mid(1);
            q.halfSide = side;
            q.halfAxis = a == u"x" ? 0 : a == u"y" ? 1 : a == u"z" ? 2 : -1;
        };
        if (h.isString()) axisOf(h.toString());
        else if (h.isObject()) {
            axisOf(h.toObject().value(QStringLiteral("axis")).toString());
            q.halfAt = h.toObject().value(QStringLiteral("at")).toDouble(0);
            if (const QJsonValue sd = h.toObject().value(QStringLiteral("side")); sd.isDouble()) q.halfSide = sd.toDouble() < 0 ? -1 : 1;
        }
        if (q.halfAxis < 0) why = QStringLiteral("half is \"x\", \"y\" or \"z\" (the world plane through 0; \"+y\" / \"-y\" the side kept) or {\"axis\": \"y\", \"at\": 0, \"side\": 1}.");  // i18n: as is (for the AI client)
    }
    for (const auto& v : req.value(QStringLiteral("regions")).toArray()) {
        const QJsonObject o = v.toObject();
        dn::CheckRequest::Region g;
        g.name = o.value(QStringLiteral("name")).toString(QStringLiteral("region %1").arg(q.regions.size() + 1)).toStdString();
        if (const QJsonObject b = o.value(QStringLiteral("box")).toObject(); !b.isEmpty()) {
            const QJsonArray lo = b.value(QStringLiteral("min")).toArray(), hi = b.value(QStringLiteral("max")).toArray();
            if (lo.size() == 3 && hi.size() == 3)
                g.box = ON_BoundingBox(ON_3dPoint(lo[0].toDouble(), lo[1].toDouble(), lo[2].toDouble()), ON_3dPoint(hi[0].toDouble(), hi[1].toDouble(), hi[2].toDouble()));
            else why = QStringLiteral("a region's box is {\"min\": [x, y, z], \"max\": [x, y, z]}.");  // i18n: as is (for the AI client)
        }
        for (const auto& f : o.value(QStringLiteral("faces")).toArray()) g.faces.push_back(f.toInt());
        for (const auto& f : o.value(QStringLiteral("ids")).toArray()) g.ids.push_back(dn::ObjectId(f.toDouble()));
        if (!g.box && g.faces.empty() && g.ids.empty()) why = QStringLiteral("each region needs a box, faces (the SubD's face ids) or ids.");  // i18n: as is (for the AI client)
        q.regions.push_back(std::move(g));
    }
    // Card LIKE (docs/commands/likeness.md): likeness={...} (McpLikeness.cpp reads it).
    if (!dnmcp::likeness::requestOf(req, q.likeness, why)) return q;
    if (q.likeness && q.checks.empty()) q.checks.push_back("likeness");
    if ((!q.fitWay.empty() || q.halfAxis >= 0 || !q.regions.empty() || req.value(QStringLiteral("colour_map")).toBool()) && q.checks.empty())
        q.checks.push_back("deviation");
    // Card 35L-D (the eval's image tasks; control channel only): points to measure the deviation from, or points to spread.
    for (const auto& p : req.value(QStringLiteral("points")).toArray())
        if (const QJsonArray a = p.toArray(); a.size() == 3) q.referencePoints.emplace_back(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
    q.samplePoints = req.value(QStringLiteral("sample")).toInt();
    // expect: one requirement or a list of them (a plan step's expect, card 31A).
    const QJsonValue ex = req.value(QStringLiteral("expect"));
    const QJsonArray exList = ex.isArray() ? ex.toArray() : ex.isObject() ? QJsonArray{ex} : QJsonArray{};
    static const QStringList known = {QStringLiteral("id"),     QStringLiteral("kind"),  QStringLiteral("closed"), QStringLiteral("valid"),
                                      QStringLiteral("size"),   QStringLiteral("min"),   QStringLiteral("max"),    QStringLiteral("centre"),
                                      QStringLiteral("center"), QStringLiteral("volume"), QStringLiteral("area"),  QStringLiteral("length"),
                                      QStringLiteral("radius"), QStringLiteral("faces"), QStringLiteral("edges"),  QStringLiteral("tol"),
                                      QStringLiteral("rel_tol")};
    for (const auto& v : exList) {
        const QJsonObject o = v.toObject();
        dn::Expect e;
        if (o.value(QStringLiteral("id")).isDouble()) e.id = dn::ObjectId(o.value(QStringLiteral("id")).toDouble());
        if (o.value(QStringLiteral("kind")).isString()) e.kind = o.value(QStringLiteral("kind")).toString().toStdString();
        if (o.value(QStringLiteral("closed")).isBool()) e.closed = o.value(QStringLiteral("closed")).toBool();
        if (o.value(QStringLiteral("valid")).isBool()) e.valid = o.value(QStringLiteral("valid")).toBool();
        if (const auto s = vec(o, "size")) e.size = ON_3dVector(s->x, s->y, s->z);
        e.min = vec(o, "min");
        e.max = vec(o, "max");
        e.centre = vec(o, "centre");
        if (!e.centre) e.centre = vec(o, "center");
        e.volume = number(o, "volume");
        e.area = number(o, "area");
        e.length = number(o, "length");
        e.radius = number(o, "radius");
        if (const auto f = number(o, "faces")) e.faces = int(*f);
        if (const auto f = number(o, "edges")) e.edges = int(*f);
        e.tol = number(o, "tol");
        e.relTol = number(o, "rel_tol");
        for (auto it = o.begin(); it != o.end(); ++it)
            if (!known.contains(it.key())) e.ignored.push_back(it.key().toStdString());
        q.expect.push_back(e);
    }
    // symmetry: "x" / "y" / "z" (the plane across that axis through the objects' middle), or {plane, origin, normal}.
    const QJsonValue sym = req.value(QStringLiteral("symmetry"));
    if (sym.isString() || sym.isObject() || sym.toBool()) {
        dn::SymmetryPlane p;
        if (sym.isString()) p.axis = sym.toString().toStdString();
        if (sym.isObject()) {
            const QJsonObject o = sym.toObject();
            p.axis = o.value(QStringLiteral("plane")).toString(o.value(QStringLiteral("axis")).toString()).toStdString();
            p.origin = vec(o, "origin");
            if (const auto n = vec(o, "normal")) p.normal = ON_3dVector(n->x, n->y, n->z);
        }
        q.symmetry = p;
    }
    return q;
}

QJsonArray rectOf(const QWidget* w, const QWidget* window)
{
    const QPoint tl = window->mapFromGlobal(w->mapToGlobal(QPoint(0, 0)));
    return {tl.x(), tl.y(), w->width(), w->height()};
}

QString plain(QString t)
{
    // Rich text (a coloured "<b>U</b>" label) read as its words.
    if (t.contains(QLatin1Char('<'))) t.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
    return t.remove(QLatin1Char('&')).trimmed();
}

void sendClick(QWidget* w, const QPoint& local, Qt::MouseButton button)
{
    const QPointF g = w->mapToGlobal(local);
    QMouseEvent move(QEvent::MouseMove, QPointF(local), g, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &move);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(local), g, button, button, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(local), g, button, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &release);
}

std::optional<Qt::Key> keyNamed(const QString& name)
{
    const QString n = name.toLower();
    if (n == u"enter" || n == u"return") return Qt::Key_Return;
    if (n == u"escape" || n == u"esc") return Qt::Key_Escape;
    if (n == u"tab") return Qt::Key_Tab;
    if (n == u"backspace") return Qt::Key_Backspace;
    if (n == u"delete") return Qt::Key_Delete;
    if (n == u"up") return Qt::Key_Up;
    if (n == u"down") return Qt::Key_Down;
    if (n == u"left") return Qt::Key_Left;
    if (n == u"right") return Qt::Key_Right;
    if (n == u"space") return Qt::Key_Space;
    if (n == u"pageup") return Qt::Key_PageUp;
    if (n == u"pagedown") return Qt::Key_PageDown;
    if (n == u"home") return Qt::Key_Home;
    if (n == u"end") return Qt::Key_End;
    // F1 ... F12 (batch 17: F8 Ortho, F9 Grid Snap, docs/commands/grid_snap.md).
    if (n.size() >= 2 && n.size() <= 3 && n[0] == u'f') {
        bool ok = false;
        const int k = n.mid(1).toInt(&ok);
        if (ok && k >= 1 && k <= 12) return Qt::Key(Qt::Key_F1 + k - 1);
    }
    // A letter or digit (the SubD keys, docs/commands/subd_keys_modes.md): "g", "3"; "shift+e" with Shift.
    const QString one = n.startsWith(u"shift+") ? n.mid(6) : n;
    if (one.size() == 1 && one[0].isLetterOrNumber() && one[0].unicode() < 128) return Qt::Key(one[0].toUpper().unicode());
    return std::nullopt;
}

// A control's label: its buddy QLabel, or the label beside it in a form.
QString labelOf(const QWidget* w)
{
    for (QLabel* l : w->window()->findChildren<QLabel*>())
        if (l->buddy() == w) return plain(l->text()).remove(QLatin1Char(':'));
    for (QWidget* p = w->parentWidget(); p; p = p->parentWidget())
        if (auto* form = qobject_cast<QFormLayout*>(p->layout()))
            if (QWidget* l = form->labelForField(const_cast<QWidget*>(w)))
                if (auto* ql = qobject_cast<QLabel*>(l)) return plain(ql->text()).remove(QLatin1Char(':'));
    // Else the words just to its left on the same row (a label laid out beside it in a grid or row).
    const QWidget* win = w->window();
    const QRect r(w->mapTo(win, QPoint(0, 0)), w->size());
    const QLabel* best = nullptr;
    int gap = 1 << 30;
    for (QLabel* l : win->findChildren<QLabel*>()) {
        if (!l->isVisibleTo(win) || l->buddy() || plain(l->text()).isEmpty()) continue;
        const QRect lr(l->mapTo(win, QPoint(0, 0)), l->size());
        if (lr.right() > r.left() + 2 || std::abs(lr.center().y() - r.center().y()) > r.height() / 2 + 2) continue;
        if (r.left() - lr.right() < gap) gap = r.left() - lr.right(), best = l;
    }
    return best && gap < 200 ? plain(best->text()).remove(QLatin1Char(':')) : QString();
}

bool sameText(QString a, QString b)
{
    auto norm = [](QString t) { return plain(t).remove(QStringLiteral("…")).remove(QStringLiteral("...")).trimmed().toLower(); };
    // The English name works in either language (b given in English, a shown translated).
    // Qt's own buttons (Don't Save, Cancel) in its translation.
    const QByteArray qt = b.toUtf8();
    return norm(a) == norm(b) || norm(a) == norm(qtr(b)) ||
           norm(a) == norm(QCoreApplication::translate("QPlatformTheme", qt.constData())) ||
           norm(a) == norm(QCoreApplication::translate("QDialogButtonBox", qt.constData()));
}

// A window's controls, as a person sees them: buttons, fields, choices, lists and the words on it.
QJsonArray controlsOf(QWidget* win)
{
    QJsonArray out;
    for (QWidget* w : win->findChildren<QWidget*>()) {
        if (!w->isVisibleTo(win)) continue;
        QJsonObject e;
        if (auto* b = qobject_cast<QAbstractButton*>(w)) {
            if (qobject_cast<QToolButton*>(w) && b->text().isEmpty() && b->toolTip().isEmpty()) continue;
            e = {{"kind", qobject_cast<QCheckBox*>(w) ? "check" : qobject_cast<QRadioButton*>(w) ? "radio" : "button"},
                 {"text", plain(b->text().isEmpty() ? b->toolTip() : b->text())}};
            if (b->isCheckable()) e["checked"] = b->isChecked();
        } else if (auto* c = qobject_cast<QComboBox*>(w)) {
            QJsonArray items;
            for (int i = 0; i < c->count(); ++i) items.append(c->itemText(i));
            e = {{"kind", "choice"}, {"value", c->currentText()}, {"items", items}};
        } else if (auto* sb = qobject_cast<QAbstractSpinBox*>(w)) {
            e = {{"kind", "number"}, {"value", sb->text()}};
        } else if (auto* le = qobject_cast<QLineEdit*>(w)) {
            if (qobject_cast<QAbstractSpinBox*>(w->parentWidget()) || qobject_cast<QComboBox*>(w->parentWidget())) continue;
            e = {{"kind", "text"}, {"value", le->text()}};
        } else if (auto* sl = qobject_cast<QSlider*>(w)) {
            e = {{"kind", "slider"}, {"value", sl->value()}, {"min", sl->minimum()}, {"max", sl->maximum()}};
        } else if (auto* lw = qobject_cast<QListWidget*>(w)) {
            QJsonArray items;
            for (int i = 0; i < lw->count(); ++i)
                if (!lw->item(i)->isHidden()) items.append(lw->item(i)->text());  // rows a filter or a folded group hides left out
            e = {{"kind", "list"}, {"items", items}, {"current", lw->currentItem() ? lw->currentItem()->text() : QString()}};
        } else if (auto* l = qobject_cast<QLabel*>(w)) {
            if (l->buddy() || plain(l->text()).isEmpty()) continue;
            e = {{"kind", "label"}, {"text", plain(l->text())}};
        } else if (qobject_cast<QPlainTextEdit*>(w) || qobject_cast<QTextEdit*>(w)) {
            // Card 39Q: a box of several lines (the Script Editor's code and output, a file's notes): its text, a long one
            // cut (a box to type in: its start; one only to read, an output: its end). `set` fills one to type in.
            auto* pt = qobject_cast<QPlainTextEdit*>(w);
            auto* te = qobject_cast<QTextEdit*>(w);
            const bool readOnly = pt ? pt->isReadOnly() : te->isReadOnly();
            QString text = pt ? pt->toPlainText() : te->toPlainText();
            const int lines = int(text.count(u'\n')) + (text.isEmpty() ? 0 : 1);
            constexpr int most = 2000;
            const bool cut = text.size() > most;
            if (cut) text = readOnly ? text.right(most) : text.left(most);
            e = {{"kind", readOnly ? "text shown" : "text box"}, {"value", text}, {"lines", lines}};
            if (cut) e["cut"] = readOnly ? "start left out" : "end left out";
        } else {
            continue;
        }
        if (!w->objectName().isEmpty() && !w->objectName().startsWith(u"qt_")) e["name"] = w->objectName();
        if (const QString l = labelOf(w); !l.isEmpty()) e["label"] = l;
        e["enabled"] = w->isEnabled();
        e["rect"] = rectOf(w, win);
        out.append(e);
    }
    return out;
}

// The control named `target` in a window: by its object name, its text or its label.
QWidget* controlNamed(QWidget* win, const QString& target)
{
    QWidget* byText = nullptr;
    QWidget* container = nullptr;  // a plain widget of that name (a settings page "Notes" holding the box "notes")
    for (QWidget* w : win->findChildren<QWidget*>()) {
        if (!w->isVisibleTo(win)) continue;
        if (w->objectName().compare(target, Qt::CaseInsensitive) == 0) {
            if (w->metaObject() != &QWidget::staticMetaObject) return w;
            if (!container) container = w;
        }
        if (auto* b = qobject_cast<QAbstractButton*>(w); b && !byText && (sameText(b->text(), target) || sameText(b->toolTip(), target))) byText = w;
        if (!byText && !qobject_cast<QLabel*>(w) && sameText(labelOf(w), target)) byText = w;
    }
    return byText ? byText : container;
}

}  // namespace

// Card CODEGEN2 (MainWindowGenerators.cpp): dn.check inside a code generator: the check tool's arguments read as the MCP
// check reads them, run on the generator's scratch model.
QJsonObject mcpCheckOn(const dn::Document& doc, const QJsonObject& req)
{
    QString why;
    const dn::CheckRequest q = checkRequestOf(req, why);
    if (!why.isEmpty()) return fail(why);
    QJsonObject r = jsonOf(dn::runChecks(doc, q));
    if (r.contains(QStringLiteral("error"))) return fail(r.value(QStringLiteral("error")).toString());
    return done(r);
}

bool MainWindow::controlWindowKind(const QWidget* w)
{
    if (!w || !w->isWindow() || qobject_cast<const QMenu*>(w)) return false;
    const Qt::WindowType t = w->windowType();
    return t == Qt::Dialog || t == Qt::Tool || t == Qt::Window || t == Qt::Sheet;
}

QWidget* MainWindow::frontWindow() const
{
    if (QWidget* m = QApplication::activeModalWidget(); m && m != this && m->isVisible()) return m;
    if (QWidget* a = QApplication::activeWindow(); a && a != this && a->isVisible() && controlWindowKind(a)) return a;
    return nullptr;
}

void MainWindow::setAiControl(bool on)
{
    if (on) {
        if (!m_control) {
            m_control = new ControlServer([this](const QJsonObject& r) { return handleControlLogged(r); }, this);  // card 36B: logged
            m_runner.setInputObserver([this](const std::string& s) { mcpInputObserved(s); });
        }
        qApp->installEventFilter(this);  // windows opening while a request is answered (see eventFilter)
        // File windows of Qt's own (not macOS's panel, whose controls are not DNURBS's widgets) while an AI client may work
        // them: their fields and buttons are seen and pressed like any other window's.
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
        QString why;
        if (!m_control->start(m_controlPath.isEmpty() ? ControlServer::defaultPath() : m_controlPath, &why)) {
            say(QStringLiteral("AI control could not start: %1").arg(why));
            on = false;
        } else {
            say(QStringLiteral("AI control on: an AI client on this computer can see and work this window (Tools > Allow AI Control, or the AI mark in the status bar, turns it off)."));
        }
    } else if (m_control && m_control->listening()) {
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, false);
        m_control->stop();
        say(QStringLiteral("AI control off."));
    }
    if (m_aiAction) {
        const QSignalBlocker block(m_aiAction);
        m_aiAction->setChecked(on);
    }
    if (m_aiBadge) {
        alignAiBadge();  // shown or hidden, under WhereIs
    }
    if (m_aiBarButton) {
        const QSignalBlocker block(m_aiBarButton);
        m_aiBarButton->setChecked(on);
    }
    m_aiOwns = false;
}

bool MainWindow::aiControl() const { return m_control && m_control->listening(); }

QPixmap MainWindow::grabWindow() const
{
    QPixmap shot = const_cast<MainWindow*>(this)->grab();
    QPainter p(&shot);
    if (QWidget* f = openFlyout(); f && f->isVisible()) p.drawPixmap(mapFromGlobal(f->mapToGlobal(QPoint(0, 0))), f->grab());
    if (QWidget* m = matchList(); m && m->isVisible()) p.drawPixmap(mapFromGlobal(m->mapToGlobal(QPoint(0, 0))), m->grab());
    return shot;
}

// Card 60C (docs/commands/batch60_ai_reliability.md): every answer says the document's revision after the request, so the
// MCP bridge tells a client the revision it read (reading tools) or left (changing ones) without asking again.
QJsonObject MainWindow::handleControl(const QJsonObject& req)
{
    m_mcpWriteNote.clear();
    if (headless()) headlessRequestBegan();
    QJsonObject r = handleControlRequest(req);
    if (headless()) headlessRequestEnded(r);  // 2026-12-25: stopped for memory: said with the answer
    r["revision"] = qint64(m_doc.revision());
    // 2026-12-24: what a question about writing a file came to (a folder allowed for the session, or not asked for that).
    if (!m_mcpWriteNote.isEmpty()) r["write_note"] = std::exchange(m_mcpWriteNote, QString());
    return r;
}

QJsonObject MainWindow::handleControlRequest(const QJsonObject& req)
{
    const QString cmd = req.value(QStringLiteral("cmd")).toString();
    struct Lap {  // DNURBS_IO_TIMING: a run request's start and end among the file stages
        bool on;
        explicit Lap(bool o) : on(o) { if (on) dn::ioLap("control: run asked"); }
        ~Lap() { if (on) dn::ioLap("control: run answered"); }
    } lap(cmd == u"run");
    // Roadmap 15, item 2 (docs/commands/long_commands.md): the request came while a command computes (read inside its
    // progress window's turn of the event loop). What reads is answered, with what the work is at; Escape asks the
    // work to stop (the command ends as cancelled at its next step); anything else is refused and told why. Before,
    // Escape was dropped without a word and the answer showed the command's last prompt as if it waited for input.
    if (const QJsonObject computing = computingNow(); !computing.isEmpty()) {
        if (cmd == u"key") {
            const auto key = keyNamed(req.value(QStringLiteral("key")).toString());
            if (key && *key == Qt::Key_Escape && !m_workingInBackground) {
                m_stopComputing = true;
                return done({{"computing", computing},
                             {"stopping", QStringLiteral("%1: asked to stop. It stops at its next step, most often within a few seconds, and ends as cancelled with the "
                                                         "model as it was; get_state shows 'computing' until it has stopped.")
                                              .arg(computingWords(computing))}});
            }
        }
        static const QStringList reads = {QStringLiteral("state"), QStringLiteral("scene"), QStringLiteral("object"), QStringLiteral("history"),
                                          QStringLiteral("revision"), QStringLiteral("memory"), QStringLiteral("hello")};
        if (!reads.contains(cmd))
            return fail(m_workingInBackground
                            ? QStringLiteral("%1: nothing can be run, typed, picked or changed until it has finished (it cannot be stopped). get_state "
                                             "shows 'computing' while it works and no 'computing' once it is done.").arg(computingWords(computing))
                            : QStringLiteral("%1: nothing can be run, typed, picked or changed until it has finished. get_state shows 'computing' "
                                       "(what, percent, seconds) while it works and no 'computing' once it is done; send_input key=Escape stops it.")
                            .arg(computingWords(computing)));
    }
    // Acting while the user runs a command of their own would get in their way: not done.
    static const QStringList acting = {QStringLiteral("click"), QStringLiteral("tab"), QStringLiteral("menu"), QStringLiteral("type"),
                                       QStringLiteral("key"), QStringLiteral("view"), QStringLiteral("press"), QStringLiteral("set"),
                                       QStringLiteral("run"),
                                       QStringLiteral("parts"), QStringLiteral("part"), QStringLiteral("push_face"),  // batch 27A
                                       QStringLiteral("give_object"),  // batch 28A
                                       QStringLiteral("plan"),         // batch 31A
                                       QStringLiteral("name_object"), QStringLiteral("history_value"),  // batch 32C
                                       QStringLiteral("subd"),   // card 34C
                                       QStringLiteral("arch"),  // card 35B
                                       QStringLiteral("reference"),   // cards 35L-0 / 35L-A
                                       QStringLiteral("code")};       // card 37F: run_code
    // Reading a viewport's camera (docs/commands/camera_views.md) changes nothing: allowed at any time.
    const bool acts = acting.contains(cmd) && !(cmd == u"view" && req.value(QStringLiteral("action")).toString() == u"camera" && !cameraRequestSets(req));
    if (acts && m_runner.active() && !m_aiOwns)
        return fail(QStringLiteral("The user is running %1: not touched (ask them, or wait).").arg(QString::fromStdString(m_runner.runningName())));
    auto after = [&](QJsonObject o) {
        QApplication::processEvents();
        m_aiOwns = m_runner.active();
        o["running"] = m_runner.active() ? QString::fromStdString(m_runner.runningName()) : QString();
        o["prompt"] = QString::fromStdString(m_runner.promptLine());
        return done(o);
    };

    // Card 77K: what the user changed outside the undo history before this request counts as theirs (looked at before the
    // request's source is set); what the request changed there is looked at as it ends (before the source is reset).
    if (!m_runner.active()) m_doc.noteOutsideChanges();
    // Card 45H: whether this request came through the MCP service (an Architecture card asked to run a file command is
    // then refused, so the file permission is checked on run_command itself).
    const QScopedValueRollback<bool> viaMcp(m_controlViaMcp, req.value(QStringLiteral("via")).toString() == u"mcp");
    struct NoteOutside {
        MainWindow* w;
        ~NoteOutside() { if (!w->m_runner.active()) w->m_doc.noteOutsideChanges(); }
    } noteOutside{this};
    // Card 71D: what the request changed outside commands is recorded while it still counts as the AI client's.
    struct FlushActions {
        MainWindow* w;
        ~FlushActions() { if (w->m_actions) w->m_actions->flush(); }
    } flushActions{this};
    // Card 60D (MainWindowHeadless.cpp): headless, the window-only requests answered "no window", and its quit.
    if (headless())
        if (auto r = headlessRefusal(req, cmd)) return *r;
    // Through the MCP service (docs/commands/mcp.md): held to the permission the user chose.
    if (req.value(QStringLiteral("via")).toString() == u"mcp")
        if (auto refused = mcpGate(req, cmd)) return *refused;
    // Card PAUSEAI: run_script's Python is not through MCP's gate; while it runs, its requests are refused the same.
    if (req.value(QStringLiteral("via")).toString() != u"mcp" && aiOrigin())
        if (auto refused = pausedRequestRefusal(req, cmd)) return *refused;
    // Card 39O1 (docs/commands/control_channel.md): `real` input through the window system (MainWindowRealInput.cpp).
    if (realInputWanted(req, cmd)) return realInputRequest(req, cmd);
    if (cmd == u"render_request") return renderRequest();  // docs/commands/ai_render.md
    // Batch 31A (docs/commands/ai_native_plan_check.md): a plan's start and end (MainWindowMcpPlan.cpp).
    if (cmd == u"plan") return mcpPlanRequest(req);
    // Batch 33A (docs/commands/ai_native_intents.md): an intent's calls (MainWindowMcpIntent.cpp).
    if (cmd == u"intent") return mcpIntentRequest(req);
    if (cmd == u"code") return mcpCodeRequest(req);  // card 37F (MainWindowMcpCode.cpp)
    if (cmd == u"subd") return mcpSubDRequest(req);  // card 34C (MainWindowMcpSubD.cpp)
    if (cmd == u"arch") return mcpArchRequest(req);  // card 35B (MainWindowMcpArch.cpp)
    if (cmd == u"hello" || cmd == u"commands" || cmd == u"describe" || cmd == u"markup" || cmd == u"select") {
        if (cmd == u"select" && m_runner.active() && !m_aiOwns)
            return fail(QStringLiteral("The user is running %1: not touched (ask them, or wait).").arg(QString::fromStdString(m_runner.runningName())));
        return mcpRequest(req, cmd);
    }
    // Batch 32C (docs/commands/ai_native_features.md): names, tags, relations, history values (src/MainWindowMcpDesign.cpp).
    if (cmd == u"tracery_plate_ui") return traceryPlateUi(req);  // card 47F: the plate window, for tests
    if (cmd == u"find_objects" || cmd == u"relations" || cmd == u"name_object" || cmd == u"history_value" || cmd == u"tracery_relations" ||
        cmd == u"spaces")
        return mcpDesignRequest(req, cmd);  // tracery_relations: card 47F; spaces: card 72F
    if (cmd == u"building") return mcpBuildingRequest(req);  // card 35C (src/MainWindowMcpBuilding.cpp)
    if (cmd == u"component") return done(dnmcp::components::windowAnswer(m_doc, req));  // card 50D: describe_component (McpComponents.cpp)
    if (cmd == u"sculpt_evaluation") return dnmcp::sculpt::evaluationAnswer(req.value(QStringLiteral("picture")).toBool(true));  // card SCULPT-AI-B
    if (cmd == u"sculpt_probe") return dnmcp::sculpt::probeAnswer(m_doc, req);  // card SCULPT-AI-C: the form read in numbers
    if (cmd == u"sculpt_levels") return dnmcp::sculpt::levelsAnswer(m_doc, req);  // card SCULPT-AI-F: levels and layers read
    if (cmd == u"sculpt_mask") return dnmcp::sculpt::maskAnswer(m_doc, req);  // card SCULPT-AI-G: what is masked
    if (cmd == u"sculpt_report") return dnmcp::sculpt::windowAnswer();  // card SCULPT-AI-A: the last SculptStroke's report (McpSculpt.cpp)
    if (cmd == u"styles" || cmd == u"style_write" || cmd == u"design_move" || cmd == u"style_image" || cmd == u"style_sheet" || cmd == u"form_style" || cmd == u"form_image" || cmd == u"vehicle_image") return mcpStylesRequest(req, cmd);  // card 49F (MainWindowStyles.cpp)
    if (cmd == u"callouts") return mcpCalloutsRequest(req);
    if (cmd == u"schedule") {  // card 51B (MainWindowSchedule.cpp)
        if (req.value(QStringLiteral("show")).toBool()) showSchedulePanel();
        return mcpScheduleRequest(req);
    }
    if (cmd == u"drawings") return mcpDrawingsRequest(req);      // card 57E (MainWindowDrawings.cpp)
    if (cmd == u"options") return mcpOptionsRequest(req);        // card 51C (MainWindowDesignOptions.cpp)
    if (cmd == u"modifiers") return mcpModifiersRequest(req);    // card 62A (MainWindowModifiers.cpp)
    if (cmd == u"params") return mcpParamsRequest(req);          // card 62C (MainWindowParams.cpp)
    if (cmd == u"constraints") return mcpConstraintsRequest(req);  // card 62C: relations op=keep | release | list_kept
    if (cmd == u"fields") return mcpFieldsRequest(req);          // card 62D (MainWindowFields.cpp)
    if (cmd == u"cloners") return mcpClonersRequest(req);        // card 62E (MainWindowCloners.cpp)
    if (cmd == u"export") return mcpExportRequest(req);          // card 71A (MainWindowExport.cpp)
    if (cmd == u"render_window") return mcpRenderWindowRequest(req);  // card THREE-RENDER (MainWindowRenderWindow.cpp)
    if (cmd == u"adjust_last") return mcpAdjustLastRequest(req);  // card 71C (MainWindowAdjustLast.cpp)
    if (cmd == u"drawcut_ui") {  // card DCUT-3: tests and pictures only (not offered through MCP)
        // Not while the user runs a command; a DrawCut its Apply starts is the channel's, as one run by "run" is.
        if (m_runner.active() && !m_aiOwns)
            return fail(QStringLiteral("The user is running %1: not touched (ask them, or wait).").arg(QString::fromStdString(m_runner.runningName())));
        const QJsonObject r = drawCutUiRequest(req);
        m_aiOwns = m_runner.active();
        return r;
    }
    if (cmd == u"adjust_last_ui") return adjustLastUiRequest(req);  // card 71C: tests and pictures only (not offered through MCP)
    if (cmd == u"genslider_ui") return genSliderUiRequest(req);  // card GENSLIDER: tests and pictures only (not offered through MCP)
    if (cmd == u"assets") return mcpAssetsRequest(req);          // card 71E (MainWindowAssets.cpp)
    if (cmd == u"assets_ui") return assetsUiRequest(req);        // card 71E: tests and pictures only (not offered through MCP)
    if (cmd == u"explore") return exploreControl(req);           // card 72C (MainWindowExplore.cpp)
    if (cmd == u"design_loop") return designLoopControl(req);    // batch 55 (MainWindowMcpDesignLoop.cpp)
    if (cmd == u"cloth") return mcpClothRequest(req);            // card 63A (MainWindowCloth.cpp)
    if (cmd == u"read_music") return mcpMusicRequest(req);       // card 64A (MainWindowMusic.cpp)
    if (cmd == u"node_tool_ui") return nodeToolUiRequest(req);   // card 71F: tests and pictures only (not offered through MCP)
    if (cmd == u"node_ui") return nodeUiRequest(req, false);       // card 72A: as nodes op=ui, and action=shot (pictures)
    if (cmd == u"fields_ui") return fieldsUiRequest(req);        // card 62D: tests and pictures only (not offered through MCP)
    if (cmd == u"options_ui") return optionsUiRequest(req);    // card 51C: tests and pictures only (not offered through MCP)
    if (cmd == u"struct_system") return mcpStructSystemRequest(req);  // card 52E: MCP's structure tool (MainWindowStructure.cpp)
    if (cmd == u"diagram_views_ui") return diagramViewsUiRequest(req);  // card 51D: tests and pictures only (not offered through MCP)
    if (cmd == u"schedule_ui") return scheduleUiRequest(req);  // card 51B: tests and pictures only (not offered through MCP)
    if (cmd == u"storyboard") return mcpStoryboardRequest(req);
    if (cmd == u"diagram") return mcpDiagramRequest(req);          // card 41C (MainWindowMcpDiagram.cpp)    // card 39X2 (MainWindowStoryboard.cpp)
    if (cmd == u"tracery_panel_ui") {  // the Tracery panel: tests and pictures only (not offered through MCP)
        // Not while the user runs a command (reading what the panel shows is allowed); a command one of its buttons
        // starts here is the channel's, as one run by "run" is.
        const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("state"));
        if (op != u"state" && m_runner.active() && !m_aiOwns)
            return fail(QStringLiteral("The user is running %1: not touched (ask them, or wait).").arg(QString::fromStdString(m_runner.runningName())));
        const QJsonObject r = traceryPanelUi(req);
        if (op == u"press") m_aiOwns = m_runner.active();
        return r;
    }
    if (cmd == u"tracery_ui") return traceryUiRequest(req);  // card 47B: tests only (not offered through MCP)
    if (cmd == u"storyboard_ui") return storyboardUiRequest(req);  // card 39X2: tests only (not offered through MCP)  // card 39I (src/MainWindowCallouts.cpp)
    if (cmd == u"logic" && req.value(QStringLiteral("action")).toString() == u"structure") return mcpStructureRequest(m_doc, req);  // card 39L (McpStructure.h)
    if (cmd == u"proportions" || cmd == u"reference" || cmd == u"overlay" || cmd == u"logic") return mcpReferenceRequest(req, cmd);  // cards 35L-0 / 35L-A; 35L-D: logic
    // Batch 27A (docs/commands/mcp_ai_modeling.md): faces and edges by index (src/MainWindowMcpParts.cpp).
    if (cmd == u"parts" || cmd == u"part" || cmd == u"push_face" || cmd == u"give_object") return mcpPartsRequest(req, cmd);  // give_object: batch 28A
    // Batch 27D (docs/commands/mcp_ai_modeling.md): node kinds and guides, Python scripts, and the graph answered compactly
    // for MCP clients.
    if (cmd == u"nodes_kinds" || cmd == u"describe_node" || cmd == u"script" || cmd == u"save_as" ||  // save_as: card 38C
        (cmd == u"nodes" && req.value(QStringLiteral("via")).toString() == u"mcp"))
        return mcpNodesRequest(req, cmd);
    if (cmd == u"nodes") return nodesControl(req);  // the node editor's graph (docs/commands/nodes.md)
    // Card 60C: the revision, and what changed after a given one (expected_revision's check in the MCP bridge).
    if (cmd == u"revision") {
        QJsonObject o{{"revision", qint64(m_doc.revision())}};
        if (req.value(QStringLiteral("since")).isDouble()) {
            const auto since = static_cast<unsigned long>(std::max<qint64>(0, req.value(QStringLiteral("since")).toInteger()));
            o["changed"] = since != m_doc.revision();
            o["text"] = QString::fromStdString(dn::revisionChangesText(m_doc.revisions(), since));
        }
        return done(o);
    }
    if (cmd == u"state") {
        QJsonObject o;
        o["running"] = m_runner.active() ? QString::fromStdString(m_runner.runningName()) : QString();
        o["startedByAI"] = m_runner.active() && m_aiOwns;
        if (m_player && !m_runner.busy()) m_player->resumeIfEnded();  // card 39Z: not "playing" with nothing left running
        o["playing"] = scriptLinesPlaying();  // a `run` request's lines still going (docs/commands/scripting_extensions.md)
        if (QJsonObject r = lastRunOutcome(); !r.isEmpty()) o["last_run"] = r;  // batch 27C: how the last `run` ended
        if (!m_mcpFileAsk.isEmpty()) o["file_command"] = m_mcpFileAsk;           // batch 31C
        o["face_names_lost"] = mcpLostFaceNames(m_doc);                           // card 39J3 (McpPartsFilters.h)
#ifdef DNURBS_HAS_SPARKLE
        if (dn::update::configured()) o["update"] = dn::update::stateJson();  // card RELEASE: a newer version, for AI clients
#endif
        o["prompt"] = QString::fromStdString(m_runner.promptLine());
        // Roadmap 15, item 2: the command is computing, not waiting at that prompt.
        if (const QJsonObject computing = computingNow(); !computing.isEmpty()) {
            o["computing"] = computing;
            o["prompt"] = computingWords(computing) + (m_workingInBackground ? QStringLiteral(": not waiting for input.") : QStringLiteral(": not waiting for input. send_input key=Escape stops it."));
        }
        o["objects"] = int(m_doc.objects().size());
        o["selected"] = int(m_doc.selected().size());
        // Card UNDO1: what the undo history keeps of its own (as worked out when each step was made) and its cap (0: none).
        o["undo"] = QJsonObject{{"steps", int(m_doc.undoCount() - m_doc.undoStepsDropped())},
                                {"mb", std::round(double(m_doc.undoBytesQuick()) / 104857.6) / 10.0},
                                {"cap_mb", qint64(dn::Document::undoMemoryCap() >> 20)},
                                {"dropped_steps", qint64(m_doc.undoStepsDropped())}};
        // The model's units (docs/commands/mcp.md): what numbers typed into commands mean.
        o["units"] = [&] {
            switch (m_doc.units()) {
            case ON::LengthUnitSystem::Millimeters: return QStringLiteral("millimeters");
            case ON::LengthUnitSystem::Centimeters: return QStringLiteral("centimeters");
            case ON::LengthUnitSystem::Meters: return QStringLiteral("meters");
            case ON::LengthUnitSystem::Inches: return QStringLiteral("inches");
            case ON::LengthUnitSystem::Feet: return QStringLiteral("feet");
            case ON::LengthUnitSystem::None: return QStringLiteral("none");
            default: return QStringLiteral("other");
            }
        }();
        // Card 77N: the model's absolute tolerance in those units (Units Tolerance= sets it): details near it cannot be made.
        o["tolerance"] = QString::fromStdString(dn::unitsNumber(m_doc.absoluteTolerance())).toDouble();
        o["tab"] = m_toolTabs ? m_toolTabs->tabText(m_toolTabs->currentIndex()) : QString();
        o["window"] = QJsonArray{width(), height()};
        o["window_least"] = QJsonArray{minimumSizeHint().width(), minimumSizeHint().height()};
        if (headless()) {  // card 60D: no window on screen; where unsaved changes go on quit, where files may be written
            o["headless"] = true;
            o["recovery_file"] = headlessRecoveryPath();
            o["checkpoint_info"] = headlessCheckpointInfoPath();  // 2026-12-25: read by the bridge when this one ends unasked
            o["model_file"] = m_path;  // 2026-12-25: where the model is saved ("": never saved) and whether it has changes not saved there
            o["unsaved_changes"] = isWindowModified();
            o["files"] = QJsonArray::fromStringList(m_headlessSetup.files);
        }
        return done(o);
    }
    // Card 39M2a: what is on screen besides the model (MainWindowMcpLook.cpp); MCP's bridge says what a call changed.
    if (cmd == u"look") return done(mcpLook());
    // DNURBS's other windows (the user, 2026-11-16: the AI could not press their buttons): listed with their controls,
    // a button pressed or a field set the way a person would, by its text, label or name.
    auto windowNamed = [&](const QString& name) -> QWidget* {
        // "main": the main window itself (its panels' buttons and fields; docs/commands/ai_render.md).
        if (name.compare(QStringLiteral("main"), Qt::CaseInsensitive) == 0) return this;
        QWidget* front = frontWindow();
        if (name.isEmpty()) {
            if (front) return front;
            // None in front, but just one open: that one.
            QWidget* only = nullptr;
            int open = 0;
            for (QWidget* w : QApplication::topLevelWidgets())
                if (w != this && w->isVisible() && controlWindowKind(w)) only = w, ++open;
            return open == 1 ? only : nullptr;
        }
        for (QWidget* w : QApplication::topLevelWidgets())
            if (w != this && w->isVisible() && controlWindowKind(w) &&
                (w->windowTitle().compare(name, Qt::CaseInsensitive) == 0 || w->objectName().compare(name, Qt::CaseInsensitive) == 0))
                return w;
        for (QWidget* w : QApplication::topLevelWidgets())
            if (w != this && w->isVisible() && controlWindowKind(w) && w->windowTitle().contains(name, Qt::CaseInsensitive)) return w;
        return nullptr;
    };
    if (cmd == u"windows") {
        QJsonArray list;
        QWidget* front = frontWindow();
        for (QWidget* w : QApplication::topLevelWidgets()) {
            if (w == this || !w->isVisible() || !controlWindowKind(w)) continue;
            QJsonObject e{{"title", w->windowTitle()},
                          {"name", w->objectName()},
                          {"modal", w->isModal() || w->windowModality() != Qt::NonModal},
                          {"front", w == front},
                          {"size", QJsonArray{w->width(), w->height()}}};
            if (req.value(QStringLiteral("controls")).toBool(true)) e["controls"] = controlsOf(w);
            list.append(e);
        }
        return done({{"windows", list}});
    }
    if (cmd == u"press" || cmd == u"set") {
        QWidget* win = windowNamed(req.value(QStringLiteral("window")).toString());
        if (!win) return fail(QStringLiteral("No Sophicfire window like that is open (windows lists them)."));
        const QString target = req.value(QStringLiteral("target")).toString();
        // A file window (Qt's own while AI control is on): `set file <path>` chooses the file, `press Open` (Save, OK,
        // Choose) takes it, `press Cancel` closes it; its other controls work as in any window.
        if (auto* fd = qobject_cast<QFileDialog*>(win); fd && (cmd == u"set" ? target.compare(QStringLiteral("file"), Qt::CaseInsensitive) == 0
                                                                          : !qobject_cast<QAbstractButton*>(controlNamed(win, target)))) {
            if (cmd == u"set") {
                const QString path = req.value(QStringLiteral("value")).toString();
                say(QStringLiteral("[AI] file %1").arg(path));
                fd->selectFile(path);
                // A file not there yet (Save As) leaves the name box as it was: its name typed there too.
                if (auto* name = fd->findChild<QLineEdit*>(QStringLiteral("fileNameEdit")))
                    name->setText(QFileInfo(path).fileName());
                return after({});
            }
            const QString t = target.toLower();
            say(QStringLiteral("[AI] press %1 in %2").arg(target, win->windowTitle()));
            if (t.startsWith(u"cancel")) fd->reject();
            else if (t.startsWith(u"open") || t.startsWith(u"save") || t.startsWith(u"ok") || t.startsWith(u"choose")) static_cast<QDialog*>(fd)->accept();  // QFileDialog::accept, through QDialog (protected there)
            else return fail(QStringLiteral("A file window takes `set file <path>`, then `press Open` (or Save, OK), or `press Cancel`."));
            return after({});
        }
        if (cmd == u"press") {
            // A list's item by its text, else a button.
            for (QListWidget* lw : win->findChildren<QListWidget*>())
                for (int i = 0; i < lw->count(); ++i)
                    if (sameText(lw->item(i)->text(), target) && lw->isVisibleTo(win) && !lw->item(i)->isHidden()) {
                        const QPoint at = lw->visualItemRect(lw->item(i)).center();
                        say(QStringLiteral("[AI] press %1 in %2").arg(target, win->windowTitle()));
                        sendClick(lw->viewport(), at, Qt::LeftButton);
                        if (req.value(QStringLiteral("double")).toBool()) {
                            QMouseEvent dbl(QEvent::MouseButtonDblClick, QPointF(at), lw->viewport()->mapToGlobal(QPointF(at)), Qt::LeftButton,
                                            Qt::LeftButton, Qt::NoModifier);
                            QCoreApplication::sendEvent(lw->viewport(), &dbl);
                        }
                        return after({});
                    }
            auto* b = qobject_cast<QAbstractButton*>(controlNamed(win, target));
            // Card 58E: `press Close` on a window without a Close button of its own closes the window, as its title bar's
            // close button does (a dialog: as Esc). The main window is not closed this way.
            if (!b && (sameText(target, QStringLiteral("Close")) || sameText(target, QStringLiteral("Close window")) || target == u"关闭" || target == u"×")) {
                if (win == this) return fail(QStringLiteral("The main window is not closed with press (quit Sophicfire itself)."));
                say(QStringLiteral("[AI] close %1").arg(win->windowTitle()));
                const QPointer<QWidget> alive(win);
                if (auto* dlg = qobject_cast<QDialog*>(win)) dlg->reject();
                else win->close();
                QCoreApplication::processEvents();
                return after({{"closed", alive.isNull() || !alive->isVisible()}});
            }
            if (!b) return fail(QStringLiteral("No button or list item \"%1\" in %2.").arg(target, win->windowTitle()));
            if (!b->isEnabled()) return fail(QStringLiteral("\"%1\" is greyed.").arg(target));
            say(QStringLiteral("[AI] press %1 in %2").arg(target, win->windowTitle()));
            const QPointer<QWidget> alive(win);
            sendClick(b, b->rect().center(), Qt::LeftButton);
            return after({{"closed", alive.isNull() || !alive->isVisible()}});
        }
        QWidget* w = controlNamed(win, target);
        if (!w) return fail(QStringLiteral("No field \"%1\" in %2.").arg(target, win->windowTitle()));
        if (!w->isEnabled()) return fail(QStringLiteral("\"%1\" is greyed.").arg(target));
        const QString value = req.value(QStringLiteral("value")).toString();
        say(QStringLiteral("[AI] set %1 = %2 in %3").arg(target, value, win->windowTitle()));
        // Each finished as a person's edit is (the user, 2026-11-16: MoveUVN's boxes act when the edit is finished): a
        // choice chosen, a number typed and Enter, a slider pressed, moved and let go.
        if (auto* c = qobject_cast<QComboBox*>(w)) {
            const int i = c->findText(value, Qt::MatchFixedString);
            if (i < 0) return fail(QStringLiteral("\"%1\" is not one of the choices.").arg(value));
            c->setCurrentIndex(i);
            emit c->activated(i);
        } else if (auto* d = qobject_cast<QDoubleSpinBox*>(w)) {
            d->setFocus();
            d->setValue(value.toDouble());
            emit d->editingFinished();
        } else if (auto* i = qobject_cast<QSpinBox*>(w)) {
            i->setFocus();
            i->setValue(value.toInt());
            emit i->editingFinished();
        } else if (auto* sb = qobject_cast<QAbstractSpinBox*>(w)) {
            if (auto* le = sb->findChild<QLineEdit*>()) le->setText(value);
            sb->interpretText();
            emit sb->editingFinished();
        } else if (auto* sl = qobject_cast<QSlider*>(w)) {
            sl->setSliderDown(true);
            sl->setValue(value.toInt());
            sl->setSliderDown(false);  // let go: sliderReleased
        } else if (auto* cb = qobject_cast<QAbstractButton*>(w); cb && cb->isCheckable()) {
            const bool want = value.compare(QStringLiteral("yes"), Qt::CaseInsensitive) == 0 || value == u"1" ||
                              value.compare(QStringLiteral("on"), Qt::CaseInsensitive) == 0 || value.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0;
            if (cb->isChecked() != want) cb->click();  // as a person's click (toggled, clicked); a sent mouse click missed in a panel
        } else if (auto* le = qobject_cast<QLineEdit*>(w)) {
            le->setFocus();
            le->setText(value);
            emit le->editingFinished();
        } else if (auto* te = qobject_cast<QPlainTextEdit*>(w)) {  // a text of several lines (the file's notes)
            te->setFocus();
            te->setPlainText(value);
        } else {
            return fail(QStringLiteral("\"%1\" takes no value.").arg(target));
        }
        return after({});
    }
    if (cmd == u"screenshot") {
        QPixmap shot;
        QString note;
        QString view = req.value(QStringLiteral("view")).toString();
        // Card 60D: headless, no window to shoot: the Perspective viewport.
        const bool headlessView = view.isEmpty() && headless() && !req.contains(QStringLiteral("window"));
        if (headlessView) view = QStringLiteral("Perspective");
        if (req.contains(QStringLiteral("menus"))) {
            // A menu and its submenus drawn open side by side, each beside the item that opens it (docs/commands/
            // ui_placement.md: "menus": ["menu.tools", "menu.tools_live_modeling"]). Drawn by Qt, not the native menu bar.
            QList<QPixmap> parts;
            QList<int> tops;
            QMenu* prev = nullptr;
            int top = 0;
            for (const QJsonValue& v : req.value(QStringLiteral("menus")).toArray()) {
                QMenu* m = m_menus.value(v.toString());
                if (!m) return fail(QStringLiteral("No menu %1 (menu ids are in the registry's layout).").arg(v.toString()));
                if (prev)
                    for (QAction* a : prev->actions())
                        if (a->menu() == m) {
                            top += prev->actionGeometry(a).top();
                            prev->setActiveAction(a);
                        }
                m->ensurePolished();
                m->adjustSize();
                parts << m->grab();
                tops << top;
                prev = m;
            }
            // Laid out in the grabs' own pixels (a Retina grab is twice the menu's size in points).
            const qreal dpr = parts.isEmpty() ? 1.0 : parts.front().devicePixelRatio();
            for (int i = 0; i < parts.size(); ++i) {
                parts[i].setDevicePixelRatio(1.0);
                tops[i] = qRound(tops[i] * dpr);
            }
            int w = 0, h = 0;
            for (int i = 0; i < parts.size(); ++i) {
                w += parts[i].width();
                h = std::max(h, tops[i] + parts[i].height());
            }
            shot = QPixmap(std::max(w, 1), std::max(h, 1));
            shot.fill(Qt::white);
            QPainter p(&shot);
            for (int i = 0, x = 0; i < parts.size(); x += parts[i].width(), ++i) p.drawPixmap(x, tops[i], parts[i]);
        } else if (req.contains(QStringLiteral("window"))) {
            QWidget* win = windowNamed(req.value(QStringLiteral("window")).toString());
            if (!win) return fail(QStringLiteral("No Sophicfire window like that is open."));
            shot = win->grab();
        } else if (view.isEmpty()) shot = grabWindow();
        else {
            // Card 45G: "Perspective" after SouthWestView and the like renamed that viewport: the shown one that is not a plan
            // or an elevation (the 45G scoring run's screenshots failed with "No viewport named Perspective is shown").
            ViewportWidget* pick = nullptr;
            for (ViewportWidget* vp : m_viewports)
                if (!pick && vp->title().compare(view, Qt::CaseInsensitive) == 0) pick = vp;
            if (!pick && view.compare(QStringLiteral("Perspective"), Qt::CaseInsensitive) == 0) {
                static const QStringList flat = {QStringLiteral("Top"), QStringLiteral("Bottom"), QStringLiteral("Front"), QStringLiteral("Back"),
                                                 QStringLiteral("Left"), QStringLiteral("Right")};
                for (ViewportWidget* vp : m_viewports)
                    if (!pick && vp->isVisible() && !flat.contains(vp->title(), Qt::CaseInsensitive)) pick = vp;
            }
            for (ViewportWidget* vp : m_viewports)
                if (vp == pick) {
                    note = mcpShowViewport(vp);  // card 37D: shown again when the layout hid it; a view of nothing says so
                    // Card 37E: a Perspective view left in Wireframe is shot shaded (the view keeps its mode); display= asks
                    // for a mode ("as_is" keeps the view's).
                    const QString display = req.value(QStringLiteral("display")).toString();
                    const auto keep = vp->displayMode();
                    std::optional<ViewportWidget::DisplayMode> want;
                    if (!display.isEmpty() && display.compare(QStringLiteral("as_is"), Qt::CaseInsensitive) != 0) {
                        want = ViewportWidget::displayModeNamed(display);
                        if (!want) return fail(QStringLiteral("display is shaded, wireframe, ghosted, xray, ... or as_is (not %1).").arg(display));
                    } else if (display.isEmpty() && vp->view() == ViewportWidget::View::Perspective && keep == ViewportWidget::DisplayMode::Wireframe) {
                        want = ViewportWidget::DisplayMode::Shaded;
                        note += QStringLiteral("Drawn Shaded: the Perspective view is set to Wireframe (display=\"as_is\" shoots it as it is). ");
                    }
                    // 2026-12-24 (docs/commands/feedback_0_4_0.md): width= / height= draw the view again at that size, off
                    // the screen (as ViewCaptureToFile does), instead of grabbing the widget's own pixels: a headless
                    // Sophicfire's viewport is 499 x 352, and max_width only ever made a picture smaller. Headless
                    // with no size asked: max_width across (1400 when that is not given either).
                    int askW = req.value(QStringLiteral("width")).toInt(0), askH = req.value(QStringLiteral("height")).toInt(0);
                    if (askW <= 0 && askH <= 0 && headless()) askW = std::clamp(req.value(QStringLiteral("max_width")).toInt(1400), 64, 4096);
                    const QSize seen = vp->width() > 0 && vp->height() > 0 ? vp->size() : QSize(4, 3);
                    double zoom = 0, cx = 0, cy = 0;  // a sized picture: the view enlarged by `zoom` about its middle
                    if (askW > 0 || askH > 0) {
                        if (askW <= 0) askW = qRound(double(askH) * seen.width() / seen.height());
                        if (askH <= 0) askH = qRound(double(askW) * seen.height() / seen.width());
                        if (askW < 16 || askH < 16 || askW > 4096 || askH > 4096)
                            return fail(QStringLiteral("width and height are 16 to 4096 pixels each (asked: %1 x %2).").arg(askW).arg(askH));
                        ViewportWidget::CaptureOptions o;
                        o.width = askW, o.height = askH;
                        o.grid = o.axes = true;  // as on the screen (a view with its grid off draws none here either)
                        if (want) o.mode = *want;
                        QString why;
                        const QImage img = vp->capture(o, &why);
                        if (img.isNull()) return fail(why.isEmpty() ? QStringLiteral("The picture could not be drawn at %1 x %2.").arg(askW).arg(askH) : why);
                        shot = QPixmap::fromImage(img);
                        shot.setDevicePixelRatio(1.0);
                        zoom = ViewportWidget::captureZoom(seen, QSize(askW, askH));
                        cx = askW / 2.0 - seen.width() / 2.0 * zoom, cy = askH / 2.0 - seen.height() / 2.0 * zoom;
                        if (req.value(QStringLiteral("gumball")).toBool(false)) note += QStringLiteral("A picture drawn at a size asked has no gumball. ");
                    } else {
                        if (want && *want != keep) vp->setDisplayMode(*want);
                        shot = req.value(QStringLiteral("gumball")).toBool(false) ? vp->grab() : vp->grabWithoutGumball();  // card 58G: no gumball unless asked
                        if (want && *want != keep) vp->setDisplayMode(keep);
                    }
                    // card 48D: compose's frame (the root rectangle in the view), in the view's own pixels
                    if (const QJsonArray c = req.value(QStringLiteral("crop")).toArray(); c.size() == 4) {
                        const double k = shot.devicePixelRatio();
                        const QRect r = (zoom > 0 ? QRectF(cx + c.at(0).toDouble() * zoom, cy + c.at(1).toDouble() * zoom, c.at(2).toDouble() * zoom, c.at(3).toDouble() * zoom)
                                                  : QRectF(c.at(0).toDouble() * k, c.at(1).toDouble() * k, c.at(2).toDouble() * k, c.at(3).toDouble() * k))
                                            .toAlignedRect() & shot.rect();
                        if (!r.isEmpty()) shot = shot.copy(r);
                    }
                    const QString empty = mcpViewEmptyNote(vp);
                    if (!empty.isEmpty()) note += (note.isEmpty() ? QString() : QStringLiteral(" ")) + empty;
                }
            if (shot.isNull()) return fail(QStringLiteral("No viewport named %1.").arg(view));
        }
        if (headlessView) note = QStringLiteral("Headless (no window): the Perspective viewport. ") + note;
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        shot.save(&buf, "PNG");
        return done({{"png", QString::fromLatin1(png.toBase64())}, {"size", QJsonArray{shot.width(), shot.height()}}, {"scale", shot.devicePixelRatio()}, {"note", note}});
    }
    if (cmd == u"ui") {
        QJsonArray buttons;
        for (CommandButton* b : findChildren<CommandButton*>()) {
            const ToolButtonDef& d = b->def();
            if (d.left.isEmpty() && d.right.isEmpty() && b->commandNames().isEmpty()) continue;
            QJsonObject e{{"left", d.left}, {"label", d.label}, {"enabled", !b->muted()}, {"visible", b->isVisible()}};
            if (!d.right.isEmpty()) e["right"] = d.right, e["rightLabel"] = d.rightLabel;
            if (!d.flyout.isEmpty()) e["flyout"] = d.flyout;
            if (b->isVisible()) e["rect"] = rectOf(b, this);
            buttons.append(e);
        }
        QJsonArray tabs;
        if (m_toolTabs)
            for (int i = 0; i < m_toolTabs->count(); ++i) {
                const QRect r = m_toolTabs->tabRect(i).translated(m_toolTabs->mapTo(this, QPoint()));
                tabs.append(QJsonObject{{"name", m_toolTabs->tabText(i)}, {"current", i == m_toolTabs->currentIndex()},
                                        {"rect", QJsonArray{r.x(), r.y(), r.width(), r.height()}}});
            }
        QJsonArray views;
        for (ViewportWidget* vp : m_viewports)
            if (vp->isVisible()) views.append(QJsonObject{{"name", vp->title()}, {"rect", rectOf(vp, this)}});
        // The AI row under the viewports, left to right (docs/commands/ui_placement.md).
        QJsonArray row;
        if (auto* bar = findChild<QWidget*>(QStringLiteral("aiToolRow")); bar && bar->layout())
            for (int i = 0; i < bar->layout()->count(); ++i)
                if (auto* b = qobject_cast<QToolButton*>(bar->layout()->itemAt(i)->widget())) {
                    const QString id = b->property("commandId").toString();
                    QJsonObject e{{"id", id}, {"name", b->objectName()}, {"tip", b->toolTip()},
                                  {"artwork", PlaceholderIcon::hasArtwork(id)}};
                    if (b->isVisible()) e["rect"] = rectOf(b, this);
                    row.append(e);
                }
        // Card 58F: the status bar's widgets (snaps, the units, Repeat, the AI badge ...), left to right, with their places.
        QJsonArray status;
        if (QStatusBar* bar = statusBar()) {
            QList<QWidget*> parts;
            for (QWidget* w : bar->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
                if (w->isVisibleTo(this) && !qobject_cast<QSizeGrip*>(w)) {  // shown with the window (headless too)
                    if (w->objectName() == u"pickMode") {  // card 77R: its buttons (Object, Point, Edge, Face)
                        for (QToolButton* b : w->findChildren<QToolButton*>())
                            if (b->isVisibleTo(this)) parts << b;
                    } else {
                        parts << w;
                    }
                }
            std::sort(parts.begin(), parts.end(), [this](QWidget* a, QWidget* b) { return a->mapTo(this, QPoint()).x() < b->mapTo(this, QPoint()).x(); });
            for (QWidget* w : parts) {
                QJsonObject e{{"name", w->objectName()}, {"class", QString::fromLatin1(w->metaObject()->className())}, {"rect", rectOf(w, this)}};
                if (auto* b = qobject_cast<QAbstractButton*>(w)) {
                    e["text"] = plain(b->text());
                    if (b->isCheckable()) e["checked"] = b->isChecked();
                } else if (auto* l = qobject_cast<QLabel*>(w)) {
                    e["text"] = plain(l->text());
                }
                if (!w->toolTip().isEmpty()) e["tip"] = w->toolTip();
                status.append(e);
            }
            // Card 77S: the switches a narrow window leaves out, in the » menu.
            if (m_statusFit)
                for (QToolButton* b : m_statusFit->leftOut()) {
                    QJsonObject e{{"name", b->objectName()}, {"class", QStringLiteral("QToolButton")}, {"text", plain(b->text())}, {"in_more", true}};
                    if (b->isCheckable()) e["checked"] = b->isChecked();
                    if (!b->toolTip().isEmpty()) e["tip"] = b->toolTip();
                    status.append(e);
                }
        }
        QJsonObject o{{"buttons", buttons}, {"tabs", tabs}, {"viewports", views}, {"toolRow", row}, {"statusBar", status}};
        if (req.value(QStringLiteral("menus")).toBool()) {
            std::function<QJsonArray(const QList<QAction*>&)> walk = [&](const QList<QAction*>& acts) {
                QJsonArray out;
                for (QAction* a : acts) {
                    if (a->isSeparator()) continue;
                    QJsonObject e{{"text", plain(a->text())}, {"enabled", a->isEnabled()}};
                    if (a->isCheckable()) e["checked"] = a->isChecked();
                    if (QMenu* m = a->menu()) e["items"] = walk(m->actions());
                    out.append(e);
                }
                return out;
            };
            o["menus"] = walk(menuBar()->actions());
        }
        return done(o);
    }
    if (cmd == u"tab") {
        const QString name = req.value(QStringLiteral("name")).toString();
        for (int i = 0; m_toolTabs && i < m_toolTabs->count(); ++i)
            if (m_toolTabs->tabText(i).compare(name, Qt::CaseInsensitive) == 0 || m_toolTabs->tabText(i) == qtr(name)) {
                say(QStringLiteral("[AI] tab %1").arg(m_toolTabs->tabText(i)));
                m_toolTabs->setCurrentIndex(i);
                return after({});
            }
        return fail(QStringLiteral("No toolbar tab named %1.").arg(name));
    }
    if (cmd == u"click") {
        const bool right = req.value(QStringLiteral("right")).toBool();
        if (req.contains(QStringLiteral("at"))) {
            const QJsonArray at = req.value(QStringLiteral("at")).toArray();
            const QPoint p(at.at(0).toInt(), at.at(1).toInt());
            QWidget* w = childAt(p);
            if (!w) return fail(QStringLiteral("Nothing at %1,%2 in the window.").arg(p.x()).arg(p.y()));
            say(QStringLiteral("[AI] %1click at %2,%3").arg(right ? QStringLiteral("right-") : QString()).arg(p.x()).arg(p.y()));
            sendClick(w, w->mapFrom(this, p), right ? Qt::RightButton : Qt::LeftButton);
            return after({});
        }
        const QString id = req.value(QStringLiteral("id")).toString();
        CommandButton* hit = nullptr;
        bool asRight = right;
        auto find = [&](bool visibleOnly) {
            for (CommandButton* b : findChildren<CommandButton*>()) {
                if (visibleOnly && !b->isVisible()) continue;
                // By its left id: a left click, or with "right" a right click on that same button.
                if (b->def().left == id && (!right || !b->def().right.isEmpty())) return hit = b, asRight = right, true;
                if (b->def().right == id) return hit = b, asRight = true, true;
            }
            return false;
        };
        // On a toolbar tab or sidebar page not shown: show it first, as a person would.
        auto reveal = [&](CommandButton* b) {
            if (b->isVisible()) return;
            for (QWidget* w = b; w && w != this; w = w->parentWidget()) {
                auto* stack = qobject_cast<QStackedWidget*>(w->parentWidget());
                if (!stack || stack->currentWidget() == w) continue;
                const int i = stack->indexOf(w);
                if (m_toolTabs && stack->parentWidget() == m_toolTabs->parentWidget()) m_toolTabs->setCurrentIndex(i);
                else if (i >= 0 && i < m_sideTabs.size()) m_sideTabs[i]->click();
            }
            QApplication::processEvents();
        };
        if (!find(true) && !find(false)) {
            // Card B-A: a button of a sub-toolbar (a flyout, perhaps inside another) not opened yet: the flyouts opened
            // first, from a button that is there, as a person would.
            auto holding = [&](const QString& what, bool isToolbar) {
                for (const QString& t : m_reg.toolbarIds())
                    if (const Toolbar* tb = m_reg.toolbar(t))
                        for (const auto& d : tb->buttons)
                            if (isToolbar ? d.flyout == what : (d.left == what || d.right == what)) return t;
                return QString();
            };
            std::function<bool(const QString&, int)> open = [&](const QString& toolbar, int depth) -> bool {
                if (toolbar.isEmpty() || depth > 3) return false;
                for (CommandButton* b : findChildren<CommandButton*>())
                    if (b->def().flyout == toolbar) {
                        reveal(b);
                        showFlyout(toolbar);
                        QApplication::processEvents();
                        return true;
                    }
                return open(holding(toolbar, true), depth + 1) && open(toolbar, depth + 1);
            };
            if (!open(holding(id, false), 0) || (!find(true) && !find(false))) return fail(QStringLiteral("No button for %1.").arg(id));
        }
        reveal(hit);
        if (!hit->isVisible()) hit = nullptr;
        if (!hit) return fail(QStringLiteral("No button for %1 is shown (it is in a flyout or a menu: open the flyout first, or use menu).").arg(id));
        say(QStringLiteral("[AI] %1click %2").arg(asRight ? QStringLiteral("right-") : QString(), id));
        sendClick(hit, hit->rect().center(), asRight ? Qt::RightButton : Qt::LeftButton);
        return after({{"enabled", !hit->muted()}});
    }
    if (cmd == u"menu") {
        const QJsonArray path = req.value(QStringLiteral("path")).toArray();
        QList<QAction*> acts = menuBar()->actions();
        QAction* found = nullptr;
        for (int k = 0; k < path.size(); ++k) {
            found = nullptr;
            for (QAction* a : acts)
                if (sameText(a->text(), path.at(k).toString())) found = a;
            if (!found) return fail(QStringLiteral("No menu item %1.").arg(path.at(k).toString()));
            if (k + 1 < path.size()) {
                if (!found->menu()) return fail(QStringLiteral("%1 is not a menu.").arg(path.at(k).toString()));
                acts = found->menu()->actions();
            }
        }
        if (!found) return fail(QStringLiteral("Give the menu path, e.g. [\"Curve\", \"Circle\", \"Center, Radius\"]."));
        if (!found->isEnabled()) return fail(QStringLiteral("That menu item is greyed."));
        say(QStringLiteral("[AI] menu %1").arg(plain(found->text())));
        found->trigger();
        return after({});
    }
    if (cmd == u"type") {
        const QString text = req.value(QStringLiteral("text")).toString();
        say(QStringLiteral("[AI] type \"%1\"").arg(text));
        // Into the window in front (a field of a command's window) when one is, else the command line.
        QWidget* into = m_prompt;
        // Only a modal window takes typing (it waits for an answer); a floating one (MoveUVN, Layer States) leaves the
        // keys to the command line, as for a person typing there.
        if (QWidget* front = QApplication::activeModalWidget()) {
            into = front->focusWidget();
            if (!into) into = front->findChild<QLineEdit*>();
            if (!into) return fail(QStringLiteral("%1 has no field to type into (press or set its controls).").arg(front->windowTitle()));
        }
        into->setFocus();
        for (const QChar ch : text) {
            QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(ch));
            QCoreApplication::sendEvent(into, &press);
            QKeyEvent release(QEvent::KeyRelease, 0, Qt::NoModifier, QString(ch));
            QCoreApplication::sendEvent(into, &release);
        }
        return after({});
    }
    // Batch 20 (docs/commands/scripting_extensions.md): lines of commands played as a macro (options typed with the
    // command, as in a command file); answered at once, `state`'s "playing" says when they are done.
    if (cmd == u"run") {
        const QString text = req.value(QStringLiteral("text")).toString();
        if (text.trimmed().isEmpty()) return fail(QStringLiteral("run: no text."));
        say(QStringLiteral("[AI] run \"%1\"").arg(text.simplified()));
        ++g_runsStarted;
        playScriptLines(text, QStringLiteral("script"));
        // Batch 27C: lines that ran to their end (or stopped) at once say so here; otherwise `state`'s last_run says later.
        QJsonObject o;
        if (QJsonObject r = lastRunOutcome(); !r.isEmpty()) o["last_run"] = r;
        return after(o);
    }
    if (cmd == u"key") {
        QString name = req.value(QStringLiteral("key")).toString();
        // Held keys before it: "alt+up" (Option), "cmd+z", "ctrl+left", "shift+e" (the user, 2026-11-16: Option+arrows for
        // NudgeUVN could not be pressed).
        Qt::KeyboardModifiers held = Qt::NoModifier;
        for (bool more = true; more;) {
            more = false;
            for (const auto& [prefix, mod] : {std::pair{QStringLiteral("alt+"), Qt::AltModifier}, {QStringLiteral("option+"), Qt::AltModifier},
                                              {QStringLiteral("shift+"), Qt::ShiftModifier},
                                              {QStringLiteral("cmd+"), Qt::ControlModifier}, {QStringLiteral("ctrl+"), Qt::MetaModifier}})
                if (name.toLower().startsWith(prefix)) {
                    held |= mod;
                    name = name.mid(prefix.size());
                    more = true;
                }
        }
        const auto key = keyNamed(name);
        if (!key) return fail(QStringLiteral("Unknown key %1 (Enter, Escape, Tab, Backspace, Delete, Up, Down, Left, Right, PageUp, PageDown, Home, End, Space, F1-F12, a letter; alt+, cmd+, ctrl+, shift+ before it).").arg(name));
        // Batch 28A (docs/commands/mcp_ai_followups.md): Enter (or Space) through MCP with no command waiting and nothing
        // typed does not repeat the last command, as the user's own Enter does: an AI client easily presses it once too
        // often. It is answered with what to do instead.
        const bool enterLike = *key == Qt::Key_Return || *key == Qt::Key_Enter || *key == Qt::Key_Space;
        if (enterLike && held == Qt::NoModifier && req.value(QStringLiteral("via")).toString() == u"mcp" && !m_runner.active() &&
            !QApplication::activeModalWidget() && !scriptLinesPlaying() && m_prompt->text().trimmed().isEmpty()) {
            const QString last = QString::fromStdString(m_runner.lastName());
            say(QStringLiteral("[AI] key %1: no command is waiting (not repeated)").arg(name));  // i18n: as is (the channel's own lines are English)
            return done({{"nothing",
                          last.isEmpty() ? QStringLiteral("No command is waiting for input, so %1 did nothing (through MCP it does not repeat "
                                                          "the last command). Start one with run_command.").arg(name)
                                         : QStringLiteral("No command is waiting for input, so %1 did nothing (through MCP it does not repeat "
                                                          "the last command). To repeat the last command (%2), use run_command %2.").arg(name, last)},
                         {"running", QString()},
                         {"prompt", QString::fromStdString(m_runner.promptLine())}});
        }
        say(QStringLiteral("[AI] key %1").arg(name));
        // A modal window (one waiting for an answer) takes the key: Enter its default button, Escape closes it.
        if (QWidget* front = QApplication::activeModalWidget()) {
            QWidget* t = front->focusWidget() ? front->focusWidget() : front;
            QKeyEvent press(QEvent::KeyPress, *key, held);
            QCoreApplication::sendEvent(t, &press);
            QKeyEvent release(QEvent::KeyRelease, *key, held);
            QCoreApplication::sendEvent(t, &release);
            return after({});
        }
        // A key with Option, Cmd or Ctrl held that is one of the window's shortcuts (NudgeUVN's Option+arrows): it is
        // triggered, as the system would (a key event sent to a widget never reaches the shortcuts).
        if (held & (Qt::AltModifier | Qt::ControlModifier | Qt::MetaModifier)) {
            const QKeySequence seq(QKeyCombination(held, *key));
            for (QShortcut* sc : findChildren<QShortcut*>())
                if (sc->isEnabled() && sc->key() == seq) {
                    emit sc->activated();
                    return after({});
                }
        }
        // Delete / Backspace with the command line empty: the window's shortcut (deleting the selection), as the real key
        // does through the event filter.
        if ((*key == Qt::Key_Delete || *key == Qt::Key_Backspace) && held == Qt::NoModifier && m_prompt->text().isEmpty()) {
            for (QShortcut* sc : findChildren<QShortcut*>())
                if (sc->key() == QKeySequence(*key)) {
                    emit sc->activated();
                    return after({});
                }
        }
        if (*key >= Qt::Key_F1 && *key <= Qt::Key_F12 && held == Qt::NoModifier) {
            // A function key that is one of the window's shortcuts (F8 Ortho, F9 Grid Snap, F10 / F11 points), as the
            // system would trigger it.
            for (QShortcut* sc : findChildren<QShortcut*>())
                if (sc->isEnabled() && sc->key() == QKeySequence(*key)) {
                    emit sc->activated();
                    return after({});
                }
        }
        if (*key == Qt::Key_Escape) {
            // Escape is the window's shortcut (it cancels a command from anywhere); a key event sent to a widget never
            // reaches it.
            for (QShortcut* sc : findChildren<QShortcut*>())
                if (sc->key() == QKeySequence(Qt::Key_Escape)) {
                    emit sc->activated();
                    return after({});
                }
        }
        QWidget* target = QApplication::focusWidget();
        if (!target || target->window() != this) target = m_prompt;
        // Batch 26B (docs/commands/mcp_knowledge.md): Enter for a command that waits goes to the command line, as Escape
        // reaches the command from anywhere; after a click in a viewport the viewport has the focus and kept it.
        if ((*key == Qt::Key_Return || *key == Qt::Key_Enter) && held == Qt::NoModifier && m_runner.active()) target = m_prompt;
        const bool shift = name.toLower().startsWith(u"shift+");
        if (shift) held |= Qt::ShiftModifier;
        const QString text = held & ~Qt::ShiftModifier ? QString()
                             : *key >= Qt::Key_0 && *key <= Qt::Key_Z ? (shift ? QString(QChar(int(*key))) : QString(QChar(int(*key))).toLower())
                                                                      : QString();
        QKeyEvent press(QEvent::KeyPress, *key, held, text);
        QCoreApplication::sendEvent(target, &press);
        QKeyEvent release(QEvent::KeyRelease, *key, held, text);
        QCoreApplication::sendEvent(target, &release);
        return after({});
    }
    if (cmd == u"view") {
        const QString name = req.value(QStringLiteral("name")).toString();
        ViewportWidget* vp = nullptr;
        for (ViewportWidget* v : m_viewports)
            if (v->title().compare(name, Qt::CaseInsensitive) == 0) vp = v;
        if (name.trimmed().isEmpty()) vp = activeViewport();  // batch 32A: no view named (get_camera {}): the active one
        // Card 45G: "Perspective" (the screenshot's default) after SouthWestView and the like renamed that viewport: the
        // shown viewport that is not a plan or elevation.
        if (!vp && name.compare(QStringLiteral("Perspective"), Qt::CaseInsensitive) == 0) {
            static const QStringList flat = {QStringLiteral("Top"), QStringLiteral("Bottom"), QStringLiteral("Front"), QStringLiteral("Back"),
                                             QStringLiteral("Left"), QStringLiteral("Right")};
            for (ViewportWidget* v : m_viewports)
                if (v->isVisible() && !flat.contains(v->title(), Qt::CaseInsensitive)) {
                    vp = v;
                    break;
                }
        }
        const QString shownAgain = mcpShowViewport(vp);       // card 37D: a view the layout hid is shown again
        if (!vp || !vp->isVisible()) {
            QStringList shown;
            for (ViewportWidget* v : m_viewports)
                if (v->isVisible()) shown << v->title();
            return fail(QStringLiteral("No viewport named %1 is shown (shown: %2).").arg(name, shown.join(QStringLiteral(", "))));
        }
        if (req.value(QStringLiteral("action")).toString() == u"camera") {
            // docs/commands/camera_views.md: the camera read, and set when the request gives lens, eye, target ...
            const QString why = setCameraFromRequest(vp, req);
            if (!why.isEmpty()) return fail(why);
            QJsonObject cam = cameraJson(vp);
            if (req.contains(QStringLiteral("compose"))) cam["compose"] = mcpLastCompose();  // card 48D
            if (!shownAgain.isEmpty()) cam["note"] = shownAgain;  // card 37D
            return after(cam);
        }
        // A place: a world point [x, y, z] (where it shows in this viewport) or a screen point {"screen": [x, y]}.
        auto placeOf = [&](const QJsonValue& v) -> std::optional<QPointF> {
            if (v.isObject()) {
                const QJsonArray s = v.toObject().value(QStringLiteral("screen")).toArray();
                return QPointF(s.at(0).toDouble(), s.at(1).toDouble());
            }
            const QJsonArray a = v.toArray();
            if (a.size() < 2) return std::nullopt;
            const QPointF q = vp->worldToScreen(ON_3dPoint(a.at(0).toDouble(), a.at(1).toDouble(), a.size() > 2 ? a.at(2).toDouble() : 0));
            if (!std::isfinite(q.x()) || !std::isfinite(q.y())) return std::nullopt;
            return q;
        };
        const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("click"));
        // Batch 28A (docs/commands/mcp_ai_followups.md): "turn" (MCP's send_input click): a world point not in front of
        // the view, or off its edges, has the view turned to it first, as Zoom Selected does (the object it lies on
        // framed, the view's direction kept), and the answer says so; card 39B2: turned back once the click is given.
        QString turned;
        // Card 39B2: the camera before turning, put back once the click is given (a camera matched to a reference image
        // was lost before: the view stayed turned, inside a plan too).
        const ViewportWidget::ViewState before = vp->viewState();
        if (req.value(QStringLiteral("turn")).toBool() && req.value(QStringLiteral("at")).isArray()) {
            const QJsonArray a = req.value(QStringLiteral("at")).toArray();
            const ON_3dPoint p(a.at(0).toDouble(), a.at(1).toDouble(), a.size() > 2 ? a.at(2).toDouble() : 0);
            auto shown = [&] {
                const QPointF q = vp->worldToScreen(p);
                return std::isfinite(q.x()) && std::isfinite(q.y()) && vp->inFrontOfCamera(p) &&
                       QRectF(vp->rect()).adjusted(2, 2, -2, -2).contains(q);
            };
            // On solids' faces that all look away from a Perspective view's camera (a face at the back, an edge between
            // two such faces), the click would land on what is in front of it: turned too, to look at them from outside.
            const std::vector<ON_3dVector> normals = dn::solidFaceNormalsAt(m_doc, p, std::max(m_doc.absoluteTolerance() * 10, 1e-6));
            auto facesAway = [&] {
                if (normals.empty() || !(vp->view() == ViewportWidget::View::Perspective)) return false;
                ON_3dVector toEye = vp->cameraLocation() - p;
                if (!toEye.Unitize()) return false;
                // Turned away, or so nearly edge-on (under about 6 degrees) that a click there takes its neighbour.
                return std::all_of(normals.begin(), normals.end(), [&](const ON_3dVector& n) { return n * toEye < 0.1; });
            };
            // Batch 33C: on a face hidden behind another one (a counterbore's floor seen past the top), the click would land on
            // the face in front (RoundHole drilled from the top elsewhere): turned too, to look down its normal.
            auto hidden = [&] {
                if (normals.empty() || !shown()) return false;
                const dn::SubRef f = faceUnder(vp, vp->worldToScreen(p));
                if (!f || !f.at.IsValid()) return false;
                const double near = std::max(100 * std::max(m_doc.absoluteTolerance(), 1e-6), 1e-4 * vp->distanceFromViewer(p));
                return f.at.DistanceTo(p) > near && vp->distanceFromViewer(f.at) < vp->distanceFromViewer(p);
            };
            if (p.IsValid() && (!shown() || facesAway() || hidden())) {
                if (vp->locked()) return fail(QStringLiteral("%1 does not show %2,%3,%4 and is locked: unlock it (set_camera) or click in another view.")  // i18n: as is (for the AI client)
                                                  .arg(vp->title()).arg(p.x).arg(p.y).arg(p.z));
                // The smallest object whose box holds the point (the one clicked on), else a small box round it.
                ON_BoundingBox frame;
                double smallest = 0;
                const double tol = std::max(m_doc.absoluteTolerance() * 10, 1e-6);
                for (const dn::Object& o : m_doc.objects()) {
                    if (!m_doc.isVisible(o)) continue;
                    ON_BoundingBox b = dn::objectBox(m_doc, o);
                    if (!b.IsValid()) continue;
                    ON_BoundingBox grown = b;
                    grown.m_min -= ON_3dVector(tol, tol, tol);
                    grown.m_max += ON_3dVector(tol, tol, tol);
                    if (!grown.IsPointIn(p)) continue;
                    const double size = b.Diagonal().Length();
                    if (!frame.IsValid() || size < smallest) frame = b, smallest = size;
                }
                if (!frame.IsValid() || smallest <= tol) {
                    const double r = std::max(10.0, smallest);
                    frame = ON_BoundingBox(p - ON_3dVector(r, r, r), p + ON_3dVector(r, r, r));
                }
                // Framed as Zoom Selected (the direction kept); then, where the faces still look away (a face at the back,
                // or one seen edge-on now), turned to look at them from outside: along their normals, leaning the way the
                // view looked from, and framed again.
                vp->zoomTo(frame);
                const bool behind = hidden();
                if (facesAway() || behind) {
                    ON_3dVector out(0, 0, 0);
                    for (const ON_3dVector& n : normals) out += n;
                    if (!out.Unitize()) out = normals.front();
                    ON_3dVector back = vp->cameraLocation() - vp->targetPoint();
                    back.Unitize();
                    ON_3dVector dir = out * 2.0 + back;
                    if (!dir.Unitize() || dir * out < 0.5) dir = out;
                    vp->placeCamera(p + dir * std::max(1.0, (vp->cameraLocation() - vp->targetPoint()).Length()), p);
                    vp->zoomTo(frame);
                    if (hidden()) {  // still behind something: straight down the normal
                        vp->placeCamera(p + out * std::max(1.0, (vp->cameraLocation() - vp->targetPoint()).Length()), p);
                        vp->zoomTo(frame);
                    }
                }
                // Card 77G: a face inside a pocket or a bore (its normal looks at the opposite wall): seen from nearer and
                // nearer along its normal, until nothing stands between (the camera inside the pocket); not framed again,
                // which would pull it back out.
                if (!normals.empty() && (!shown() || facesAway() || hidden())) {
                    ON_3dVector out(0, 0, 0);
                    for (const ON_3dVector& n : normals) out += n;
                    if (!out.Unitize()) out = normals.front();
                    double reach = std::max(1e-3, (vp->cameraLocation() - p).Length());
                    vp->placeCamera(p + out * reach, p);
                    for (int k = 0; k < 12 && (!shown() || facesAway() || hidden()); ++k) {
                        reach *= 0.5;
                        vp->placeCamera(p + out * reach, p);
                    }
                }
                updateCameraGlyphs();
                if (!shown() || facesAway() || hidden()) {
                    vp->setViewState(before);  // card 77G: the camera as it was (it was left turned)
                    updateCameraGlyphs();
                    return fail(QStringLiteral("%1 cannot show %2,%3,%4 even turned to it: set_camera to look at it, or click in another view.")  // i18n: as is (for the AI client)
                                    .arg(vp->title()).arg(p.x).arg(p.y).arg(p.z));
                }
                turned = QStringLiteral("%1 did not show the point %2,%3,%4 (off the view, behind it, or on a face turned away): the view "
                                        "was turned to it for the click, then turned back: the camera is as it was.")
                             .arg(vp->title()).arg(p.x).arg(p.y).arg(p.z);
                say(QStringLiteral("[AI] %1 turned to %2,%3,%4 for the click (turned back after it)").arg(vp->title()).arg(p.x).arg(p.y).arg(p.z));  // i18n: as is
            }
        }
        const auto at = placeOf(req.value(QStringLiteral("at")));
        if (!at) return fail(QStringLiteral("Give \"at\": a world point [x, y, z] in front of the view, or {\"screen\": [x, y]}."));
        const QPointF g = vp->mapToGlobal(*at);
        // "mods": keys held for the click, e.g. "cmd+shift" (SubD parts, docs/commands/subd_select.md), "shift", "cmd".
        Qt::KeyboardModifiers mods = Qt::NoModifier;
        const QString held = req.value(QStringLiteral("mods")).toString().toLower();
        if (held.contains(QStringLiteral("shift"))) mods |= Qt::ShiftModifier;
        if (held.contains(QStringLiteral("cmd")) || held.contains(QStringLiteral("ctrl"))) mods |= Qt::ControlModifier;
        if (held.contains(QStringLiteral("alt")) || held.contains(QStringLiteral("option"))) mods |= Qt::AltModifier;
        auto send = [&](QEvent::Type t, const QPointF& p, Qt::MouseButton b, Qt::MouseButtons buttons) {
            QMouseEvent e(t, p, vp->mapToGlobal(p), b, buttons, mods);
            // The buttons held, as a real mouse leaves them for QGuiApplication::mouseButtons(): code that asks it while
            // handling the event sees the drag (the user, 2026-11-17: FilletEdge's arrow drag recursed only with a real
            // mouse, so the control channel's drags had not shown it).
            QGuiApplicationPrivate::mouse_buttons = buttons;
            QCoreApplication::sendEvent(vp, &e);
            QGuiApplicationPrivate::mouse_buttons = buttons;
        };
        say(QStringLiteral("[AI] %1 in %2").arg(action, vp->title()));
        send(QEvent::MouseMove, *at, Qt::NoButton, Qt::NoButton);
        (void)g;
        if (action == u"move") return after({});
        if (action == u"wheel") {  // "steps": wheel notches (positive away from the user), with "mods" held
            const double steps = req.value(QStringLiteral("steps")).toDouble(1);
            QWheelEvent w(*at, vp->mapToGlobal(*at), QPoint(), QPoint(0, int(std::lround(steps * 120))), Qt::NoButton, mods,
                          Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(vp, &w);
            return after({});
        }
        if (action == u"dclick") {  // a double click: two clicks, the second a double click
            // With "to": the second click lands there (two quick clicks on two places, as Qt reports them).
            const auto second = req.contains(QStringLiteral("to")) ? placeOf(req.value(QStringLiteral("to"))) : at;
            if (!second) return fail(QStringLiteral("Where the second click goes is not understood."));
            send(QEvent::MouseButtonPress, *at, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, *at, Qt::LeftButton, Qt::NoButton);
            send(QEvent::MouseButtonDblClick, *second, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, *second, Qt::LeftButton, Qt::NoButton);
            return after({});
        }
        // Card SDF-PP: "release" lets go of a drag held with "hold" (below), at "at".
        if (action == u"release") {
            send(QEvent::MouseButtonRelease, *at, Qt::LeftButton, Qt::NoButton);
            return after({});
        }
        // "rdrag": a drag with the right button (the view turns; the user, 2026-11-17: Sculpt took it for a stroke);
        // "mdrag": with the middle one (the view pans).
        const Qt::MouseButton button = action == u"rclick" || action == u"rdrag" ? Qt::RightButton : action == u"mdrag" ? Qt::MiddleButton : Qt::LeftButton;
        send(QEvent::MouseButtonPress, *at, button, button);
        if (action == u"drag" || action == u"rdrag" || action == u"mdrag") {
            const auto to = placeOf(req.value(QStringLiteral("to")));
            if (!to) {
                send(QEvent::MouseButtonRelease, *at, button, Qt::NoButton);
                return fail(QStringLiteral("A drag needs \"to\"."));
            }
            // "path": places the drag goes through on its way to "to" (a lasso's loop, a brush stroke).
            QPointF from = *at;
            // "timed" (Sculpt's speed, 2026-12-22): every view painted after each move, as while a person drags; the answer
            // has each move's milliseconds (its handling, then its painting) and the release's.
            const bool timed = req.value(QStringLiteral("timed")).toBool(false);
            QJsonArray handled, painted;
            // Card SCULPT-AI-P: with them each view's paints and where their time went (the stages --bench-orbit names),
            // summed over the drag.
            if (timed)
                for (ViewportWidget* v : m_viewports) v->m_stageTimes = {}, v->m_frames = 0;
            auto stages = [&] {
                QJsonObject all;
                for (ViewportWidget* v : m_viewports) {
                    if (!v->m_frames) continue;
                    const auto& s = v->m_stageTimes;
                    all.insert(v->title(), QJsonObject{{"paints", v->m_frames}, {"grid", s[0]}, {"mesh_build", s[1]}, {"mesh_draw", s[2]},
                                                       {"lines_build", s[3]}, {"lines_draw", s[4]}, {"rest", s[5]}});
                }
                return all;
            };
            auto step = [&](QEvent::Type t, const QPointF& p, Qt::MouseButton b, Qt::MouseButtons buttons) {
                if (!timed) return send(t, p, b, buttons);
                QElapsedTimer clock;
                clock.start();
                send(t, p, b, buttons);
                handled.append(double(clock.nsecsElapsed()) / 1e6);
                clock.restart();
                QCoreApplication::sendPostedEvents();
                for (ViewportWidget* v : m_viewports)
                    if (v->isVisible() && !paintHeld(v)) v->repaint();  // card SCULPT-AI-P: as a stroke's moves paint
                painted.append(double(clock.nsecsElapsed()) / 1e6);
            };
            for (const QJsonValue& v : req.value(QStringLiteral("path")).toArray())
                if (const auto via = placeOf(v)) {
                    for (int k = 1; k <= 6; ++k) step(QEvent::MouseMove, from + (*via - from) * (k / 6.0), Qt::NoButton, button);
                    from = *via;
                }
            for (int k = 1; k <= 12; ++k) step(QEvent::MouseMove, from + (*to - from) * (k / 12.0), Qt::NoButton, button);
            // Card SDF-PP: "hold": the button stays down (a picture of the drag on its way), until "release".
            if (!req.value(QStringLiteral("hold")).toBool(false)) step(QEvent::MouseButtonRelease, *to, button, Qt::NoButton);
            if (timed) return after({{"handled_ms", handled}, {"painted_ms", painted}, {"stages_ms", stages()}});
        } else {
            send(QEvent::MouseButtonRelease, *at, button, Qt::NoButton);
        }
        if (!turned.isEmpty()) {  // card 39B2: the camera put back
            vp->setViewState(before);
            vp->commitView();
            updateCameraGlyphs();
        }
        return after(turned.isEmpty() ? QJsonObject{} : QJsonObject{{"turned", turned}});
    }
    if (cmd == u"namedview") {
        // docs/commands/named_views.md: the saved views' names, or one put on a viewport (the active one, or "viewport"
        // by title) at once (no animation, so a screenshot right after shows it). Changes no model.
        QJsonArray names;
        for (const dn::NamedView& v : m_doc.namedViews()) names.append(QString::fromStdString(v.name));
        const QString name = req.value(QStringLiteral("name")).toString();
        if (req.value(QStringLiteral("save")).toBool()) {
            // docs/commands/camera_views.md: the active (or named) viewport's view saved under the name, its lens with it.
            if (name.isEmpty()) return fail(QStringLiteral("Give the name to save the view as."));
            if (m_runner.active()) return fail(QStringLiteral("A command is running: not saved now."));
            const QString on = req.value(QStringLiteral("viewport")).toString();
            for (ViewportWidget* v : m_viewports)
                if (!on.isEmpty() && v->title().compare(on, Qt::CaseInsensitive) == 0) activateViewport(v);
            say(QStringLiteral("[AI] named view save %1").arg(name));
            m_runner.start("NamedView", "Save " + name.toStdString());
            if (m_runner.active()) m_runner.input(dn::Input::typed("Yes"));  // the same name again: replaced
            return after({{"views", namedViewsJson()}});
        }
        if (name.isEmpty()) return done({{"views", names}, {"details", namedViewsJson()}});
        const int i = dn::namedViewIndex(m_doc.namedViews(), name.toStdString());
        if (i < 0) return fail(QStringLiteral("No view saved as \"%1\" (saved: %2).").arg(name, names.isEmpty() ? QStringLiteral("none") : QJsonDocument(names).toJson(QJsonDocument::Compact)));
        ViewportWidget* vp = activeViewport();
        const QString on = req.value(QStringLiteral("viewport")).toString();
        if (!on.isEmpty()) {
            vp = nullptr;
            for (ViewportWidget* v : m_viewports)
                if (v->title().compare(on, Qt::CaseInsensitive) == 0) vp = v;
        }
        if (!vp || !vp->isVisible()) return fail(QStringLiteral("No viewport to show it in."));
        vp->applyNamedView(m_doc.namedViews()[size_t(i)].view, req.value(QStringLiteral("animate")).toBool(false));
        if (vp == activeViewport()) m_runner.setCPlane(vp->cplane());
        say(QStringLiteral("[AI] named view %1 in %2").arg(QString::fromStdString(m_doc.namedViews()[size_t(i)].name), vp->title()));
        return after({{"viewport", vp->title()}});
    }
    if (cmd == u"memory")  // card MEM1: the process's memory, the undo history's and each cache's (MainWindowUndoEdit.cpp)
        return done(memoryReport(req.value(QStringLiteral("release")).toBool(false)));
    if (cmd == u"bench") {
        // Turns the Perspective view a step at a time, painting each, and reports the time a frame (and its stages);
        // the view is turned back after. Read-only for the model.
        if (m_runner.active() && !m_aiOwns) return fail(QStringLiteral("The user is running a command: not measured now."));
        const int frames = std::clamp(req.value(QStringLiteral("frames")).toInt(30), 1, 300);
        say(QStringLiteral("[AI] bench %1 frames").arg(frames));
        return done({{"result", benchOrbitText(frames, true)}});
    }
    if (cmd == u"history") {
        if (req.value(QStringLiteral("kind")).toString() == u"actions") return actionsHistory(req);  // card 71D (MainWindowActions.cpp)
        if (req.value(QStringLiteral("kind")).toString() == u"revisions") {
            // Card 77K: the document's revisions, each with who made it (the request's source) and what it was.
            const int n = req.value(QStringLiteral("lines")).toInt(20);
            const auto all = m_doc.revisions().since(0);
            QJsonArray lines, rows;
            for (size_t i = all.size() > size_t(std::max(n, 0)) ? all.size() - size_t(std::max(n, 0)) : 0; i < all.size(); ++i) {
                const dn::RevisionChange& c = all[i];
                QString line = QStringLiteral("r%1  %2  %3").arg(c.revision).arg(c.byAi ? QStringLiteral("[AI]") : QStringLiteral("user"),
                                                                                   QString::fromStdString(c.what.empty() ? std::string("a change") : c.what));
                if (c.objects > 0) line += QStringLiteral(": %1 object%2").arg(c.objects).arg(c.objects == 1 ? QString() : QStringLiteral("s"));
                lines.append(line);
                rows.append(QJsonObject{{"revision", qint64(c.revision)}, {"by", c.byAi ? "ai" : "user"}, {"what", QString::fromStdString(c.what)}, {"objects", c.objects}});
            }
            return done({{"lines", lines}, {"rows", rows}, {"revision", qint64(m_doc.revision())}, {"total", int(all.size())},
                         {"prompt", QString::fromStdString(m_runner.promptLine())}});
        }
        const int n = req.value(QStringLiteral("lines")).toInt(20);
        // 修正 2026-11-23 (card 39M1 found it): the whole history, not the pane's. The pane keeps 500 lines, so once it was
        // full its count stopped growing, and MCP's run_command (new lines = total after - total before) answered without
        // the command's own lines in any longer session. m_historyLines keeps every line (the CommandHistory window's).
        const QStringList& all = m_historyLines;
        QJsonArray lines;
        for (int i = std::max(0, int(all.size()) - n); i < all.size(); ++i) lines.append(all.at(i));
        return done({{"lines", lines}, {"total", int(all.size())}, {"prompt", QString::fromStdString(m_runner.promptLine())}});
    }
    if (cmd == u"scene") {
        QJsonArray objs;
        for (const dn::Object& o : m_doc.objects()) {
            // Batch 29B / 30C: CageEdit's cage is "Cage", an SDF object "SDF" (core/ObjectInfo.h).
            const QString kind = QString::fromStdString(dn::objectKindName(*o.geometry));
            const auto& layers = m_doc.layers();
            const bool layerOk = o.layer >= 0 && o.layer < int(layers.size());
            const QString layer = layerOk ? QString::fromStdString(layers[size_t(o.layer)].name) : QString();
            QJsonObject e{{"id", qint64(o.id)}, {"kind", kind}, {"layer", layer}, {"selected", m_doc.isSelected(o.id)}};
            // Batch 30C (docs/commands/ai_native_schema.md): a sublayer's full name (Make2D's lines say their view), and
            // the layer's switches when off or locked (as the object's own below).
            if (layerOk && layers[size_t(o.layer)].parent >= 0) e["layer_path"] = QString::fromStdString(dn::layerFullName(m_doc, o.layer));
            if (layerOk && !m_doc.layerShown(o.layer)) e["layer_off"] = true;
            if (layerOk && m_doc.layerLocked(o.layer)) e["layer_locked"] = true;
            if (const std::string a = dn::arch::kindNameOf(o); !a.empty()) e["arch"] = QString::fromStdString(a);  // card 35A
            if (!o.name.empty()) e["name"] = QString::fromStdString(o.name);
            if (!o.tags.empty()) {  // batch 32C: its tags and named faces (docs/commands/ai_native_features.md)
                QJsonArray tags;
                for (const std::string& t : o.tags) tags.append(QString::fromStdString(t));
                e["tags"] = tags;
            }
            if (!o.faceLabels.empty()) e["named_faces"] = int(o.faceLabels.size());
            if (o.hidden) e["hidden"] = true;
            if (o.locked) e["locked"] = true;
            if (o.reference) e["reference"] = true;  // card 39N: only a reference (reference_mesh), not part of the result
            // Card 62F: what carries values to change (its modifier layers, a cloner, a field), so a change is a value.
            if (o.modifiers && !o.modifiers->layers.empty()) e["modifiers"] = int(o.modifiers->layers.size());
            if (o.geometry && dn::isCloner(*o.geometry)) e["cloner"] = true;
            if (o.geometry && dn::isField(*o.geometry)) e["field"] = true;
            // Its box and size (batch 26A, docs/commands/mcp_knowledge.md).
            const QJsonObject box = jsonOf(dn::boxInfo(dn::objectBox(m_doc, o)));
            for (auto it = box.begin(); it != box.end(); ++it) e[it.key()] = it.value();
            // Batch 27C: with "stamps", a mark that changes whenever the object does (its geometry is replaced on every
            // edit; its layer, name, colour, visibility and groups), so an MCP client can tell what a command changed.
            if (req.value(QStringLiteral("stamps")).toBool()) {
                // Card 77K (60C's leftover): the geometry by its content, not its address, so an undo that puts back the
                // same shape (a copy of it) gives the same stamp. Worked out once per geometry (kept while it lives).
                static std::unordered_map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, quint64>> contentMarks;
                quint64 content = 0;
                if (o.geometry) {
                    auto& slot = contentMarks[o.geometry.get()];
                    if (slot.first.lock() != o.geometry) {
                        slot.first = o.geometry;
                        // Only shapes whose CRC covers all they hold (curves, surfaces, polysurfaces, meshes, SubDs, points)
                        // and that carry no user data (a cloner's or a field's recipe): the rest by address, as before.
                        const ON_Geometry& g = *o.geometry;
                        const bool byContent = !g.FirstUserData() && !ON_InstanceRef::Cast(&g) &&
                                               (ON_Curve::Cast(&g) || ON_Surface::Cast(&g) || ON_Brep::Cast(&g) || ON_Mesh::Cast(&g) ||
                                                ON_SubD::Cast(&g) || ON_Point::Cast(&g) || ON_PointCloud::Cast(&g));
                        slot.second = byContent ? (quint64(g.DataCRC(0)) << 8) ^ quint64(g.ObjectType()) ^ (quint64(1) << 63)
                                                : quint64(quintptr(&g));
                    }
                    content = slot.second;
                    if (contentMarks.size() > 4 * m_doc.objects().size() + 256)
                        for (auto it = contentMarks.begin(); it != contentMarks.end();)
                            it = it->second.first.expired() ? contentMarks.erase(it) : std::next(it);
                }
                const QString stamp = QStringLiteral("%1/%2/%3/%4/%5/%6/%7")
                                          .arg(content, 0, 16)
                                          .arg(o.layer)
                                          .arg(int(o.hidden) + 2 * int(o.locked))
                                          .arg(qHash(QString::fromStdString(o.name)))
                                          .arg(o.color.WindowsRGB())
                                          .arg(o.groups.size())
                                          .arg(o.linetype)
                                      + QStringLiteral("/%1").arg(o.tags.size() * 1000 + o.faceLabels.size())  // batch 32C
                                      // Card 39M2a: its layer turned off or on, locked or unlocked (OneLayerOff hid it).
                                      + QStringLiteral("/%1").arg(layerOk ? int(!m_doc.layerShown(o.layer)) + 2 * int(m_doc.layerLocked(o.layer)) : 0)
                                      // Card 39M2d: an instance whose block changed (AddObjectsToBlock).
                                      + QStringLiteral("/%1").arg(quint64(dn::blockContentMark(m_doc, o)), 0, 16);
                e["stamp"] = stamp;
            }
            objs.append(e);
        }
        QJsonObject r{{"objects", objs}};
        // Card 62F: the document's named parameters and kept relations, said before the objects: change a result
        // through them (params op=set) rather than by editing or remaking what they drive.
        const dn::live::Set live = dn::live::read(m_doc);
        if (!live.params.empty() || !live.constraints.empty()) {
            QStringList names;
            for (const auto& p : live.params) names << QString::fromStdString(p.name);
            QString t;
            if (!names.isEmpty())
                t = QStringLiteral("named parameters %1 drive %2 links (params op=list: what each drives; op=set changes one and "
                                   "everything linked follows)").arg(names.join(QStringLiteral(", "))).arg(live.links.size());
            if (!live.constraints.empty())
                t += (t.isEmpty() ? QString() : QStringLiteral("; ")) +
                     QStringLiteral("%1 kept relations (relations op=list_kept)").arg(live.constraints.size());
            r["live"] = t + QStringLiteral(". To change a result, change these values (get_guide live_modeling).");  // i18n: as is (for the AI client)
        }
        return done(r);
    }
    // Object details, and a polysurface's faces and edges by index (batch 26A, docs/commands/mcp_knowledge.md). Read only.
    if (cmd == u"object") {
        QJsonArray out;
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) {
            const dn::ObjectId id = dn::ObjectId(v.toDouble());
            if (const dn::Object* o = m_doc.find(id)) {
                dn::Info d = dn::objectDetails(m_doc, *o);
                dn::addDesignDetails(m_doc, *o, d);  // batch 32C: made_by, tags, named faces
                QJsonObject j = jsonOf(d);
                if (const ON_ClippingPlaneSurface* cp = o->geometry ? dn::asClippingPlane(*o->geometry) : nullptr) j["clipping"] = clippingPlaneJson(*cp);
                out.append(j);
            }
            else out.append(QJsonObject{{"id", qint64(id)}, {"error", QStringLiteral("No object with this id (get_scene lists them).")}});  // i18n: as is (for the AI client)
        }
        return done({{"objects", out}});
    }
    // Batch 31B (docs/commands/ai_native_plan_check.md): checks with pass / fail and numbers (MCP's check). Read only.
    if (cmd == u"check") {
        QString why;
        dn::CheckRequest q = checkRequestOf(req, why);
        if (!why.isEmpty()) return fail(why);
        // Card LIKE: the reference images (given, or placed in the views) and the overlay pictures.
        QStringList likenessNotes;
        if (q.likeness) {
            std::vector<std::pair<QString, dn::ViewBitmap>> bitmaps;
            for (ViewportWidget* vp : m_viewports)
                if (vp && vp->viewBitmap()) bitmaps.emplace_back(vp->title(), *vp->viewBitmap());
            if (q.likeness->ref.empty() && !q.against.empty()) q.likeness->ref = q.against;
            dnmcp::likeness::loadImages(req, bitmaps, *q.likeness, likenessNotes, why);
            if (!why.isEmpty()) return fail(why);
            q.likenessOut = std::make_shared<dn::LikenessResult>();
        }
        // 2026-12-30: off the main thread, on a copy: a large mesh's walls took half a minute with every window standing still.
        dn::Info answer;
        const std::shared_ptr<const dn::Document> copy = documentCopy();
        workInBackground(qtr("Checking the model"), [&] { answer = dn::runChecks(*copy, q); });
        QJsonObject r = jsonOf(answer);
        if (r.contains(QStringLiteral("error"))) return fail(r.value(QStringLiteral("error")).toString());
        if (q.likenessOut) {
            const QJsonObject lo = req.value(QStringLiteral("likeness")).toObject();
            const QJsonValue pv = lo.value(QStringLiteral("pictures"));
            if (!(pv.isBool() && !pv.toBool())) {
                const QString dir = pv.isString() ? pv.toString() : dnmcp::likeness::defaultDir();
                const QJsonObject pics = dnmcp::likeness::pictures(*q.likenessOut, dir, lo.value(QStringLiteral("inline")).toBool(true));
                for (auto it = pics.begin(); it != pics.end(); ++it) r[it.key()] = it.value();
            }
            if (!likenessNotes.isEmpty()) r["likeness_notes"] = QJsonArray::fromStringList(likenessNotes);
        }
        // Card FIT-C: colour_map=true also paints the model's deviation as coloured bands (DeviationMap, one undo step).
        if (req.value(QStringLiteral("colour_map")).toBool() || req.value(QStringLiteral("color_map")).toBool()) {
            auto list = [](const std::vector<dn::ObjectId>& ids) {
                QStringList s;
                for (dn::ObjectId id : ids) s << QString::number(qint64(id));
                return s.join(QLatin1Char(','));
            };
            QString line = QStringLiteral("DeviationMap");
            if (!q.ids.empty()) line += QStringLiteral(" Id=") + list(q.ids);
            if (!q.against.empty()) line += QStringLiteral(" Against=") + list(q.against);
            if (q.halfAxis >= 0)
                line += QStringLiteral(" Half=%1%2 HalfAt=%3").arg(q.halfSide < 0 ? QStringLiteral("-") : q.halfSide > 0 ? QStringLiteral("+") : QString())
                            .arg(QChar(char('x' + q.halfAxis))).arg(q.halfAt);
            if (const QJsonValue t = req.value(QStringLiteral("colour_top")); t.isDouble()) line += QStringLiteral(" Top=%1").arg(t.toDouble());
            if (const QJsonValue b = req.value(QStringLiteral("bands")); b.isDouble()) line += QStringLiteral(" Bands=%1").arg(b.toInt());
            say(QStringLiteral("[AI] run \"%1\"").arg(line));
            playScriptLines(line, QStringLiteral("script"));
            QJsonObject lr = lastRunOutcome();
            r["colour_map"] = lr.isEmpty() ? QJsonValue(QStringLiteral("DeviationMap started: %1").arg(line)) : QJsonValue(lr);
        }
        return done(r);
    }
    if (cmd == u"features") {  // batch 32B (docs/commands/ai_native_features.md): list_features
        const dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
        const dn::Object* o = m_doc.find(id);
        if (!o) return fail(QStringLiteral("No object with id %1 (get_scene lists them).").arg(qint64(id)));  // i18n: as is (for the AI client)
        const QJsonObject r = jsonOf(dn::listFeatures(m_doc, *o));
        if (r.contains(QStringLiteral("error"))) return fail(r.value(QStringLiteral("error")).toString());
        return done(r);
    }
    if (cmd == u"faces" || cmd == u"edges" || cmd == u"vertices") {  // vertices: batch 29C
        if (req.contains(QStringLiteral("plane")) || req.contains(QStringLiteral("loop"))) {  // card 39H3 (McpPartsFilters.h)
            QString why, loopSaid;
            const auto merged = mcpPlaneLoop(m_doc, req, why, loopSaid);
            QJsonObject r = merged ? handleControl(*merged) : fail(why);
            if (!loopSaid.isEmpty() && r.value(QStringLiteral("ok")).toBool()) r["loop"] = loopSaid;
            return r;
        }
        const dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
        const dn::Object* o = m_doc.find(id);
        if (!o) return fail(QStringLiteral("No object with id %1 (get_scene lists them).").arg(qint64(id)));  // i18n: as is (for the AI client)
        // Card 60A (core/PartNames.h): names= lists only the parts named (names or indices).
        std::optional<std::vector<int>> onlyNamed;
        if (req.contains(QStringLiteral("names"))) {
            QString why;
            QStringList said;
            const auto byIndex = mcpResolvePartNames(m_doc, req, why, said);
            if (!byIndex) return fail(why);
            std::vector<int> idx;
            for (const auto& v : byIndex->value(QStringLiteral("names")).toArray()) idx.push_back(v.toInt(-1));
            std::sort(idx.begin(), idx.end());
            idx.erase(std::unique(idx.begin(), idx.end()), idx.end());
            onlyNamed = std::move(idx);
        }
        const int from = req.value(QStringLiteral("from")).toInt(0);
        const int limit = req.value(QStringLiteral("limit")).toInt(dn::kMaxRows);
        // Batch 29C (docs/commands/mcp_ai_round3.md): a mesh's and a SubD's parts by index, with near / normal filters.
        dn::PartsFilter filter;
        QString filterWhy;
        auto vec3 = [&](const char* key) -> std::optional<ON_3dPoint> {
            const QJsonValue v = req.value(QLatin1String(key));
            if (v.isUndefined() || v.isNull()) return std::nullopt;
            const QJsonArray a = v.toArray();
            if (a.size() != 3 || !a[0].isDouble() || !a[1].isDouble() || !a[2].isDouble()) {
                filterWhy = QStringLiteral("%1 is three numbers: [x, y, z].").arg(QLatin1String(key));  // i18n: as is (for the AI client)
                return std::nullopt;
            }
            return ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
        };
        filter.near = vec3("near");
        if (const auto n = vec3("normal")) filter.normal = ON_3dVector(n->x, n->y, n->z);
        if (!filterWhy.isEmpty()) return fail(filterWhy);
        filter.count = req.value(QStringLiteral("count")).toInt(filter.count);
        filter.angle = req.value(QStringLiteral("angle")).toDouble(filter.angle);
        QJsonObject r;
        if (dn::hasMeshSubDParts(*o->geometry)) {
            const dn::PartKind k = cmd == u"faces" ? dn::PartKind::Face : cmd == u"edges" ? dn::PartKind::Edge : dn::PartKind::Vertex;
            // Card 34C (docs/commands/ai_freeform.md): where= picks them by a condition (MainWindowMcpSubD.cpp).
            if (req.contains(QStringLiteral("where"))) {
                QString why;
                filter.only = mcpWhereIndices(*o, int(k), req.value(QStringLiteral("where")), why);
                if (!filter.only) return fail(why);
            }
            if (onlyNamed) {  // card 60A
                if (filter.only) {
                    std::vector<int> both;
                    std::set_intersection(filter.only->begin(), filter.only->end(), onlyNamed->begin(), onlyNamed->end(), std::back_inserter(both));
                    filter.only = std::move(both);
                } else {
                    filter.only = onlyNamed;
                }
            }
            r = jsonOf(dn::listMeshSubDParts(m_doc, *o, k, from, limit, filter));
        } else if (cmd == u"vertices") {
            return fail(QStringLiteral("list_vertices is for meshes and SubD (object %1 is not one): a polysurface's corners are "  // i18n: as is
                                       "its edges' start and end (list_edges).").arg(qint64(id)));  // i18n: as is
        } else {
            // Batch 30C (docs/commands/ai_native_schema.md): near and normal filter a polysurface's faces and edges too.
            if (req.contains(QStringLiteral("where"))) {  // card 35L-B: a polysurface's parts by what they are (core/BrepWhere.h)
                QString why;
                filter.only = mcpWhereIndices(*o, int(cmd == u"faces" ? dn::PartKind::Face : dn::PartKind::Edge), req.value(QStringLiteral("where")), why);
                if (!filter.only) return fail(why);
            }
            if (onlyNamed) {  // card 60A
                if (filter.only) {
                    std::vector<int> both;
                    std::set_intersection(filter.only->begin(), filter.only->end(), onlyNamed->begin(), onlyNamed->end(), std::back_inserter(both));
                    filter.only = std::move(both);
                } else {
                    filter.only = onlyNamed;
                }
            }
            r = jsonOf(cmd == u"faces" ? dn::listFaces(m_doc, *o, from, limit, filter) : dn::listEdges(m_doc, *o, from, limit, filter));
        }
        if (r.contains(QStringLiteral("error"))) return fail(r.value(QStringLiteral("error")).toString());
        return done(r);
    }
    return fail(QStringLiteral("Unknown cmd %1 (state, screenshot, ui, tab, click, menu, type, key, run, view, history, scene, object, check, features, faces, edges, vertices).").arg(cmd));
}

// Batch 27C (docs/commands/mcp_ai_modeling.md): how the last `run` request's lines ended, from the command-line player
// itself (not from the history's words): {"run": n, "ok": true} when every line ran to its end, {"run": n, "ok": false,
// "error": why} when one could not run, or its command was cancelled (by Esc or by the command when it could not go on).
// Empty while the lines still play (a command waits) or before any run.
QJsonObject MainWindow::lastRunOutcome() const
{
    if (!m_player || g_runsStarted == 0 || m_player->playing() || m_player->stoppedAt() == 0) return {};
    QJsonObject o{{"run", g_runsStarted}, {"ok", m_player->stoppedAt() == -1}};
    if (m_player->stoppedAt() > 0) o["error"] = QString::fromStdString(m_player->stopReason());
    if (!m_player->note().empty()) o["note"] = QString::fromStdString(m_player->note());  // batch 31C: not a failure
    return o;
}
