// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49F (docs/commands/arch_styles.md §12, docs/commands/batch49_styles.md "49F"): architectural styles for an AI and
// for the user, the window's side.
//   - the user's own styles: <settings folder>/arch_styles (DNURBS_SETTINGS_DIR, else the application's data folder),
//     read at start; the document's own styles handed to the lookups whenever the document changes;
//   - control requests (MCP): styles (the document's and the user's style texts, for the bridge), style_write (write_style:
//     a style written, or one said in words, kept in the document or the user's folder), style_image (reference_image
//     op=style: a facade picture read back into a style), style_sheet (compare_styles: the comparison sheet as a PNG);
//   - the ArchStyleSheet command: the selected masses in several styles side by side, a diagram tile each, in the diagram
//     window (Export= writes the file).
//     ArchStyleSheet [Styles=classical,modernist,chinese-courtyard] [Detail=Simple|Full|Mass] [View=Axon|Plan] [Export=path]
#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <opennurbs.h>
#include <algorithm>
#include <memory>

#include "ArchStyleWindow.h"
#include "ControlServer.h"
#include "DiagramPaint.h"
#include "DiagramWindow.h"
#include "Language.h"
#include "MainWindow.h"
#include "core/Diagram.h"
#include "core/Document.h"
#include "core/FormMoves.h"
#include "core/FormStyle.h"
#include "core/StyleFit.h"
#include "core/arch/ArchFit.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStyleOwn.h"
#include "core/arch/ArchStylePhrase.h"
#include "core/arch/DesignMovesApply.h"  // card 74B
#include "core/arch/StyleReverse.h"
#include "core/arch/StyleSheet.h"

namespace st = dn::arch::style;

namespace {

QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }
QString q(const std::string& s) { return QString::fromStdString(s); }

QString stylesFolder()
{
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    const QString base = !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(base).filePath(QStringLiteral("arch_styles"));
}

QPointer<DiagramWindow> g_sheetWindow;
std::shared_ptr<dn::DiagramRequest> g_sheetRequest = std::make_shared<dn::DiagramRequest>();

// The masses: the given ids, else the selected closed solids.
std::vector<std::shared_ptr<const ON_Geometry>> massesOf(const dn::Document& doc, const std::vector<dn::ObjectId>& ids, double& heightMetres)
{
    std::vector<std::shared_ptr<const ON_Geometry>> out;
    ON_BoundingBox box;
    for (dn::ObjectId id : ids.empty() ? doc.selected() : ids) {
        const dn::Object* o = doc.find(id);
        const ON_Geometry* g = o ? o->geometry.get() : nullptr;
        const ON_Brep* b = ON_Brep::Cast(g);
        const ON_Extrusion* e = ON_Extrusion::Cast(g);
        if ((b && b->IsSolid()) || (e && e->IsSolid())) {
            out.push_back(o->geometry);
            g->GetBoundingBox(box, true);
        }
    }
    heightMetres = box.IsValid() ? (box.m_max.z - box.m_min.z) * ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters) : 0;
    return out;
}

// The Architectural style window's sample mass where nothing is selected. Card 65A: the slab test mass, 30 x 18 m and
// 12 m high, the one the ready-made pictures are made on.
ON_Brep* sampleMass(double metresPerUnit)
{
    const double w = 30 / metresPerUnit, d = 18 / metresPerUnit, z = 12 / metresPerUnit;
    const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(w, 0, 0), ON_3dPoint(w, d, 0), ON_3dPoint(0, d, 0),
                             ON_3dPoint(0, 0, z), ON_3dPoint(w, 0, z), ON_3dPoint(w, d, z), ON_3dPoint(0, d, z)};
    return ON_BrepBox(c);
}

std::vector<std::string> splitStyles(const QString& s)
{
    std::vector<std::string> out;
    for (const QString& p : s.split(QRegularExpression(QStringLiteral("[,;]")), Qt::SkipEmptyParts))
        if (!p.trimmed().isEmpty()) out.push_back(p.trimmed().toStdString());
    return out;
}

}  // namespace

void MainWindow::archStylesStartup()
{
    formStylesStartup();  // card 61D
    st::setUserFolder(stylesFolder().toStdString());
    for (const std::string& w : st::loadUserStyles(stylesFolder().toStdString()))
        say(qtr("A saved style was not read: %1", q(w)));
    st::syncDocument(m_doc);
}

void MainWindow::archStylesDocChanged()
{
    st::syncDocument(m_doc);
    formStylesDocChanged();  // card 61D
}

QJsonObject MainWindow::mcpStylesRequest(const QJsonObject& req, const QString& cmd)
{
    st::syncDocument(m_doc);
    if (cmd == u"styles") {
        QJsonArray doc, user;
        for (const std::string& t : st::documentStyleTexts(m_doc)) doc.append(q(t));
        for (const std::string& id : st::ownStyleIds(st::Origin::User)) user.append(q(st::ownStyleText(id)));
        // Card 61D: the form languages' own too.
        formStylesDocChanged();
        QJsonArray fdoc, fuser;
        for (const std::string& id : dn::style::forms().ownStyleIds(dn::style::Origin::Document)) fdoc.append(q(dn::style::forms().ownStyleText(id)));
        for (const std::string& id : dn::style::forms().ownStyleIds(dn::style::Origin::User)) fuser.append(q(dn::style::forms().ownStyleText(id)));
        return {{"ok", true}, {"document", doc}, {"user", user}, {"folder", stylesFolder()}, {"form_document", fdoc}, {"form_user", fuser}};
    }
    if (cmd == u"style_write") return styleWriteRequest(req);
    if (cmd == u"design_move") return designMoveRequest(req);  // card 74B
    if (cmd == u"style_image") return styleImageRequest(req);
    if (cmd == u"style_sheet") return styleSheetRequest(req);
    if (cmd == u"form_style") return formStyleRequest(req);  // card 61A
    if (cmd == u"form_image") return formImageRequest(req);  // card 61D: reference_image op=form_style
    if (cmd == u"vehicle_image") return vehicleImageRequest(req);  // card 67E: reference_image op=vehicle
    return fail(QStringLiteral("no such styles request: %1").arg(cmd));
}

QJsonObject MainWindow::styleWriteRequest(const QJsonObject& req)
{
    if (req.value(QStringLiteral("kind")).toString() == u"form") return formWriteRequest(req);  // card 61D
    const QString to = req.value(QStringLiteral("to")).toString(QStringLiteral("document")).toLower();
    if (to != u"document" && to != u"user") return fail(QStringLiteral("to is document (default) or user."));
    const std::string folder = stylesFolder().toStdString();
    if (req.value(QStringLiteral("list")).toBool()) {
        const std::string l = st::ownList();
        return {{"ok", true}, {"text", l.empty() ? QStringLiteral("No styles of your own yet: this document has none, and none are saved (%1).").arg(stylesFolder())
                                                 : QStringLiteral("This document's and your saved styles (%1):\n").arg(stylesFolder()) + q(l)}};
    }
    std::string why;
    if (const QString rm = req.value(QStringLiteral("remove")).toString().trimmed(); !rm.isEmpty()) {
        const bool ok = to == u"user" ? st::removeUserStyle(folder, rm.toStdString(), why) : st::removeFromDocument(m_doc, rm.toStdString(), why);
        if (!ok) return fail(q(why));
        return {{"ok", true}, {"text", to == u"user" ? QStringLiteral("Removed %1 from your saved styles.").arg(rm) : QStringLiteral("Removed %1 from this document (one undo step).").arg(rm)}};
    }
    if (const QString save = req.value(QStringLiteral("save")).toString().trimmed(); !save.isEmpty()) {
        std::string path;
        if (!st::saveToUser(save.toStdString(), path, why)) return fail(q(why));
        return {{"ok", true}, {"text", QStringLiteral("Saved %1 to your styles: %2. Every document finds it now.").arg(save, q(path))}};
    }
    dn::json::Value style;
    const QString id = req.value(QStringLiteral("id")).toString().trimmed();
    QString head;
    if (const QString phrase = req.value(QStringLiteral("phrase")).toString().trimmed(); !phrase.isEmpty()) {
        const st::Reading r = st::readPhrase(phrase.toStdString());
        if (!st::styleOf(r, style, why, id.toStdString(), phrase.toStdString())) return fail(q(why) + QStringLiteral(" (find_styles query=... shows how the words read)."));
        head = q(st::readingText(r, phrase.toStdString()));
        if (const QString n = req.value(QStringLiteral("name")).toString().trimmed(); !n.isEmpty()) {
            dn::json::Value about = *style.get("about");
            about.set("name", dn::json::Value::string(n.toStdString()));
            if (!req.contains(QStringLiteral("name_zh"))) about.set("name_zh", dn::json::Value::string(n.toStdString()));
            style.set("about", about);
        }
        if (const QString n = req.value(QStringLiteral("name_zh")).toString().trimmed(); !n.isEmpty()) {
            dn::json::Value about = *style.get("about");
            about.set("name_zh", dn::json::Value::string(n.toStdString()));
            style.set("about", about);
        }
    } else {
        const QJsonValue sv = req.value(QStringLiteral("style"));
        const std::string text = sv.isObject() ? QJsonDocument(sv.toObject()).toJson(QJsonDocument::Compact).toStdString() : sv.toString().toStdString();
        if (text.empty()) return fail(QStringLiteral("write_style needs style={...} (a style written in the format: describe_style name=schema), phrase=\"...\", remove=, save= or list=true."));
        std::string err;
        const auto v = dn::json::parse(text, &err);
        if (!v) return fail(QStringLiteral("style is not JSON: %1").arg(q(err)));
        style = *v;
        if (!id.isEmpty()) style.set("id", dn::json::Value::string(id.toStdString()));
    }
    dn::json::Value clean;
    if (!st::checkOwn(style, clean, why)) return fail(q(why));
    const bool replaced = !st::ownStyleText(clean.str("id")).empty() && st::originOf(clean.str("id")) == st::Origin::Document;
    if (!st::putInDocument(m_doc, clean, why, "Write style " + clean.str("id"))) return fail(q(why));
    QString saved;
    if (to == u"user") {
        std::string path;
        if (!st::saveUserStyle(folder, clean, path, why)) return fail(QStringLiteral("kept in the document, but not saved to your styles: %1").arg(q(why)));
        saved = QStringLiteral(" Saved to your styles too: %1 (every document finds it).").arg(q(path));
    }
    dn::json::Value whole;
    st::resolve(clean.str("id"), whole, why);
    const QString sid = q(clean.str("id"));
    QString out = head.isEmpty() ? QString() : head + QStringLiteral("\n");
    out += QStringLiteral("%1 style %2 in this document (one undo step; saved with the file).%3\nUse it: select masses, ArchStyle Style=%2 (or the "
                          "Architectural Style node, Style=%2); compare it: compare_styles styles=[\"%2\", ...]; keep it for every document: "
                          "write_style save=%2.\n\n")
               .arg(replaced ? QStringLiteral("Replaced the") : QStringLiteral("Wrote the"), sid, saved);
    out += q(st::describe(whole));
    say(qtr("Style %1 written into this document.", sid));
    return {{"ok", true}, {"text", out}, {"id", sid}};
}

// Card 74B: apply_move: the design move run on the mass or building in the document, one undo step.
QJsonObject MainWindow::designMoveRequest(const QJsonObject& req)
{
    namespace dm = dn::arch::design_moves;
    dm::ApplyArgs a;
    a.id = req.value(QStringLiteral("id")).toString().trimmed().toStdString();
    a.target = std::uint64_t(req.value(QStringLiteral("target")).toInteger());
    a.style = req.value(QStringLiteral("style")).toString().trimmed().toStdString();
    a.seed = req.value(QStringLiteral("seed")).toInt(1);
    for (const QJsonValue& u : req.value(QStringLiteral("under")).toArray()) a.under.push_back(u.toString().trimmed().toStdString());  // card 74I
    if (const QJsonValue p = req.value(QStringLiteral("params")); p.isObject()) {
        std::string why;
        const auto v = dn::json::parse(QJsonDocument(p.toObject()).toJson(QJsonDocument::Compact).toStdString(), &why);
        if (!v) return fail(QStringLiteral("params: %1").arg(q(why)));
        a.params = *v;
    } else if (!p.isUndefined() && !p.isNull()) {
        return fail(QStringLiteral("params is {\"<step>.<key>\": value} (describe_move lists the keys)."));
    }
    st::syncDocument(m_doc);
    m_doc.beginUndo("[AI] apply_move " + a.id);
    const dm::Applied r = dm::apply(m_doc, a);
    m_doc.endUndo();
    if (!r.ok) return fail(q(r.why));
    say(qtr("Design move %1 applied.", q(a.id)));
    QJsonArray made;
    for (auto id : r.made) made.append(qint64(id));
    return {{"ok", true}, {"text", q(r.text)}, {"made", made}};
}

QJsonObject MainWindow::styleImageRequest(const QJsonObject& req)
{
    // The picture: a file, or the openings read off it by the AI (rects in pixels).
    const QString path = req.value(QStringLiteral("path")).toString().trimmed();
    const double mpu = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
    st::FacadeOptions o;
    const QJsonArray box = req.value(QStringLiteral("box")).toArray();
    if (box.size() == 4)
        for (int i = 0; i < 4; ++i) o.box[i] = box.at(i).toInt(-1);
    const QJsonObject known = req.value(QStringLiteral("known")).toObject();
    o.height = known.value(QStringLiteral("height")).toDouble(0) * mpu;
    o.width = known.value(QStringLiteral("width")).toDouble(0) * mpu;
    o.metresPerPixel = req.value(QStringLiteral("units_per_px")).toDouble(0) * mpu;
    o.storeys = req.value(QStringLiteral("storeys")).toInt(0);
    st::FacadeRead fr;
    dn::proportion::Layout layout;
    const QJsonArray rects = req.value(QStringLiteral("rects")).toArray();
    if (!rects.isEmpty()) {
        // The openings given: [x0, y0, x1, y1] in pixels (from the top left), with box= the wall.
        if (box.size() != 4) return fail(QStringLiteral("rects= (the openings, pixels) needs box=[x0, y0, x1, y1]: the wall in the same pixels."));
        const double H = o.box[3] - o.box[1], W = o.box[2] - o.box[0];
        double m = o.metresPerPixel > 0 ? o.metresPerPixel : o.height > 0 ? o.height / H : o.width > 0 ? o.width / W : o.storeys > 0 ? 3.2 * o.storeys / H : 0;
        if (m <= 0) return fail(QStringLiteral("rects= needs a scale: known={\"height\": H} (the wall's height in model units), known={\"width\": W}, units_per_px or storeys."));
        layout.metersPerUnit = 1;
        dn::proportion::Rect wall;
        wall.kind = "outline", wall.x1 = W * m, wall.y1 = H * m;
        layout.rects.push_back(wall);
        for (const auto& v : rects) {
            const QJsonArray a = v.toArray();
            if (a.size() != 4) return fail(QStringLiteral("rects: each opening is [x0, y0, x1, y1] in pixels."));
            dn::proportion::Rect r;
            r.kind = "opening";
            r.x0 = (a.at(0).toDouble() - o.box[0]) * m, r.x1 = (a.at(2).toDouble() - o.box[0]) * m;
            r.y0 = (o.box[3] - a.at(3).toDouble()) * m, r.y1 = (o.box[3] - a.at(1).toDouble()) * m;
            layout.rects.push_back(r);
        }
        fr.ok = true;
        fr.scaleFrom = "given";
    } else {
        if (path.isEmpty()) return fail(QStringLiteral("op=style needs path= (the facade picture: a straight elevation, absolute path), or rects= with box=."));
        QImage img(path);
        if (img.isNull()) return fail(QStringLiteral("could not read the image %1.").arg(path));
        img = img.convertToFormat(QImage::Format_RGB888);
        st::Raster ra;
        ra.w = img.width(), ra.h = img.height();
        ra.rgb.resize(size_t(ra.w) * size_t(ra.h) * 3);
        for (int y = 0; y < ra.h; ++y) std::copy_n(img.constScanLine(y), size_t(ra.w) * 3, ra.rgb.data() + size_t(y) * size_t(ra.w) * 3);
        fr = st::readFacade(ra, o);
        if (!fr.ok) return fail(q(fr.why));
        layout = fr.layout;
    }
    const st::Measured m = st::measure(layout, fr.roofNarrows);
    st::ReverseResult res;
    std::string why;
    if (!st::styleFromFacade(m, req.value(QStringLiteral("words")).toString().toStdString(), req.value(QStringLiteral("id")).toString().toStdString(), res, why))
        return fail(q(why));
    QStringList t;
    const double unitsPerMetre = 1.0 / std::max(1e-12, mpu);
    t << QStringLiteral("Read from the facade (%1):").arg(path.isEmpty() ? QStringLiteral("the openings given") : QFileInfo(path).fileName());
    if (rects.isEmpty())
        t << QStringLiteral("- wall: pixels [%1, %2, %3, %4]; %5 openings found; scale from %6 (%7 m a pixel)")
                 .arg(fr.wall[0]).arg(fr.wall[1]).arg(fr.wall[2]).arg(fr.wall[3]).arg(fr.openings.size()).arg(q(fr.scaleFrom)).arg(fr.metresPerPixel, 0, 'g', 4);
    t << QStringLiteral("- %1 storeys, %2 rows and %3 columns of openings; storey %4 m, ground storey %5 m%6")
             .arg(m.storeys).arg(m.rows).arg(m.columns).arg(m.storey, 0, 'f', 2).arg(m.ground, 0, 'f', 2).arg(m.tallGround ? QStringLiteral(" (taller: a base)") : QString());
    t << QStringLiteral("- bay %1 m (%2 bays); window to wall %3%; windows %4, height over width %5")
             .arg(m.bay, 0, 'f', 2).arg(m.bays).arg(100 * m.windowRatio, 0, 'f', 0).arg(q(m.window)).arg(m.windowShape, 0, 'f', 2);
    t << QStringLiteral("- %1; %2%3").arg(m.symmetric ? QStringLiteral("on an axis (symmetric)") : QStringLiteral("no axis"),
                                          m.verticalAlign ? QStringLiteral("windows above each other") : QStringLiteral("windows not aligned"),
                                          m.roof.empty() ? QString() : QStringLiteral("; a pitched roof above the wall"));
    if (!m.ratios.empty()) {
        QStringList rs;
        for (const auto& r : m.ratios) rs << q(r);
        t << QStringLiteral("- 48B proportions: %1").arg(rs.join(QStringLiteral(", ")));
    }
    for (const auto& n : fr.notes) t << QStringLiteral("- note: ") + q(n);
    for (const auto& n : m.notes) t << QStringLiteral("- note: ") + q(n);
    t << QStringLiteral("In model units: storey %1, bay %2.").arg(m.storey * unitsPerMetre, 0, 'g', 5).arg(m.bay * unitsPerMetre, 0, 'g', 5);
    t << QString() << QStringLiteral("Nearest styles by these numbers:");
    for (const auto& [id, w] : res.nearest) t << QStringLiteral("- %1 (%2)").arg(q(id), q(w));
    t << QString() << QStringLiteral("The style (its parent the nearest; check the words= you add, e.g. \"pitched roof, red brick\", for what the picture cannot say):");
    t << q(dn::json::write(res.style, 1));
    if (req.value(QStringLiteral("keep")).toBool()) {
        if (!st::putInDocument(m_doc, res.style, why, "Write style " + res.style.str("id")))
            return fail(QStringLiteral("read, but not kept: %1").arg(q(why)));
        t << QString() << QStringLiteral("Kept in this document as %1 (one undo step). Use it: ArchStyle Style=%1 on the masses; change it: write_style style=<this JSON, edited>.")
                              .arg(q(res.style.str("id")));
        say(qtr("Style %1 written into this document.", q(res.style.str("id"))));
    } else {
        t << QString() << QStringLiteral("Keep it: write_style style=<this JSON> (change parent= to another of the nearest if it fits better), or this call again with keep=true; then ArchStyle Style=%1 on the masses.")
                              .arg(q(res.style.str("id")));
    }
    if (rects.isEmpty())
        t << QStringLiteral("The openings read (pixels x0, y0, x1, y1), to check against the picture or correct with rects=: %1")
                 .arg([&] {
                     QStringList l;
                     for (const auto& r : fr.openings) l << QStringLiteral("[%1,%2,%3,%4]").arg(r.x0).arg(r.y0).arg(r.x1).arg(r.y1);
                     return l.join(QStringLiteral(" "));
                 }());
    return {{"ok", true}, {"text", t.join(QLatin1Char('\n'))}, {"style", QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(res.style))).object()}};
}

QJsonObject MainWindow::styleSheetRequest(const QJsonObject& req)
{
    if (req.value(QStringLiteral("kind")).toString() == u"form") return formSheetRequest(req);  // card 61D
    std::vector<dn::ObjectId> ids;
    for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(dn::ObjectId(v.toDouble()));
    double height = 0;
    auto masses = massesOf(m_doc, ids, height);
    // Card 65A: mass= one of the fixed test masses (house, slab, tower, plot, curved) instead of the model's.
    const QString testMass = req.value(QStringLiteral("mass")).toString().trimmed().toLower();
    if (!testMass.isEmpty()) {
        std::string why;
        const double unitsPerMetre = ON::UnitScale(ON::LengthUnitSystem::Meters, m_doc.units());
        const auto g = dn::arch::previews::testMass(testMass.toStdString(), unitsPerMetre, &why);
        if (!g) return fail(q(why) + QLatin1Char('.'));
        masses = {g};
        ON_BoundingBox bb;
        g->GetBoundingBox(bb, false);
        height = (bb.m_max.z - bb.m_min.z) / unitsPerMetre;
    }
    if (masses.empty()) return fail(QStringLiteral("no masses: give ids=[...] of closed solids (boxes, extrusions, 45B masses), or select them."));
    std::vector<std::string> styles;
    for (const auto& v : req.value(QStringLiteral("styles")).toArray()) styles.push_back(v.toString().toStdString());
    if (styles.empty()) styles = st::defaultSheetStyles(height);
    st::SheetResult sr;
    std::string why;
    const QString detail = req.value(QStringLiteral("detail")).toString(QStringLiteral("simple")).toLower();
    // Card 65C: typology=regroup lays the masses out by each style's type first (keep: as they are).
    const QString typology = req.value(QStringLiteral("typology")).toString(QStringLiteral("keep")).toLower();
    if (typology != u"keep" && typology != u"regroup") return fail(QStringLiteral("typology is keep or regroup."));
    if (!st::styleSheet(masses, styles, &m_doc, sr, why, detail.toStdString(), typology.toStdString())) return fail(q(why));
    // Card 65A: blind=true leaves the names off the tiles and draws the picture in greys (a blind test reads neither).
    const bool blind = req.value(QStringLiteral("blind")).toBool(false);
    if (blind)
        for (auto& step : sr.steps) step.title.clear(), step.caption.clear();
    auto rq = std::make_shared<dn::DiagramRequest>();
    rq->steps = sr.steps;
    rq->metersPerUnit = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
    rq->style = &st::sheetDiagramStyle();
    rq->materials = req.value(QStringLiteral("materials")).toBool(true);  // card 65D: materials=false draws the faces plain
    if (req.value(QStringLiteral("view")).toString().compare(QStringLiteral("plan"), Qt::CaseInsensitive) == 0) rq->view.kind = dn::DiagramViewKind::Plan;
    const dn::DiagramSheet sheet = dn::buildDiagram(*rq);
    QJsonObject out{{"ok", true}};
    QStringList t;
    t << QStringLiteral("Style comparison: %1 tiles, the same %2 mass(es) in each style (not added to the model):").arg(sr.steps.size()).arg(masses.size());
    for (size_t i = 0; i < sr.steps.size(); ++i) t << QStringLiteral("%1. %2 (%3) - %4").arg(i + 1).arg(q(sr.styles[i]), q(sr.steps[i].title), q(sr.steps[i].caption));
    for (const auto& n : sr.notes) t << QStringLiteral("note: ") + q(n);
    t << QStringLiteral("Make the one chosen: select the masses, ArchStyle Style=<id>.");
    const QString path = req.value(QStringLiteral("export")).toString().trimmed();
    if (!path.isEmpty()) {
        QString w;
        if (!QFileInfo(path).isAbsolute()) return fail(QStringLiteral("export: give the file's whole path (/folder/styles.png)."));
        if (!writeDiagramFile(sheet, path, &w)) return fail(QStringLiteral("export: %1 was not written: %2").arg(path, w));
        t << QStringLiteral("Written to %1.").arg(path);
        out["exported"] = path;
    }
    // Card 65A: fit=true measures each style's recognition criteria on its building, and every architecture measure.
    if (req.value(QStringLiteral("fit")).toBool(false)) {
        QJsonArray fits;
        for (size_t i = 0; i < sr.buildings.size() && i < sr.styles.size(); ++i) {
            st::Json style;
            std::string w;
            QJsonObject f{{"style", q(sr.styles[i])}};
            if (st::resolve(sr.styles[i], style, w)) {
                const dn::form::FitResult r = dn::arch::fit::fit(sr.buildings[i], style);
                f["fit"] = QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(r.json()))).object();
                if (r.error.empty()) t << QStringLiteral("style_fit %1: %2 of %3 pass").arg(q(sr.styles[i])).arg(r.passed).arg(r.total());
            }
            QJsonObject ms;
            for (const auto& [name, value] : dn::arch::fit::measureAll(sr.buildings[i])) ms[q(name)] = value;
            f["measures"] = ms;
            fits.append(f);
        }
        out["fits"] = fits;
    }
    if (req.value(QStringLiteral("image")).toBool(true)) {
        QImage img = diagramImage(sheet, std::clamp(req.value(QStringLiteral("scale")).toDouble(1400.0 / std::max(1.0, sheet.width)), 0.5, 2.0));
        if (blind) img = img.convertToFormat(QImage::Format_Grayscale8);
        // Card 65A: thumb=N, the picture as N x N grey values (base64), for comparing pictures without decoding them.
        if (const int n = req.value(QStringLiteral("thumb")).toInt(0); n >= 8 && n <= 256) {
            const QImage th = img.convertToFormat(QImage::Format_Grayscale8).scaled(n, n, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            QByteArray raw;
            for (int y = 0; y < n; ++y) raw.append(reinterpret_cast<const char*>(th.constScanLine(y)), n);
            out["thumb"] = QString::fromLatin1(raw.toBase64());
        }
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        out["png"] = QString::fromLatin1(png.toBase64());
    }
    out["text"] = t.join(QLatin1Char('\n'));
    // The user sees it too: the diagram window, after the answer.
    if (req.value(QStringLiteral("window")).toBool(true)) {
        *g_sheetRequest = *rq;
        QTimer::singleShot(0, this, [this, ids = sr.styles] { showArchStyleWindow(ids); });
    }
    return out;
}

void MainWindow::showStyleSheetWindow()
{
    if (!g_sheetWindow) {
        auto request = g_sheetRequest;
        g_sheetWindow = new DiagramWindow(this, [request](int, int view, const QString&, const QString&) {
            dn::DiagramRequest r = *request;
            r.view.kind = view == 1 ? dn::DiagramViewKind::Plan : dn::DiagramViewKind::Axon;
            return r;
        });
        g_sheetWindow->setWindowTitle(qtr("Style comparison"));
        g_sheetWindow->setFixedSource(qtr("The same masses in each style"));
    }
    g_sheetWindow->setChoice(0, g_sheetRequest->view.kind == dn::DiagramViewKind::Plan ? 1 : 0);
    g_sheetWindow->show();
    g_sheetWindow->raise();
    g_sheetWindow->refresh();
}

bool MainWindow::runStyleSheetCommand(const QString& text)
{
    const QStringList words = text.split(u' ', Qt::SkipEmptyParts);
    if (words.isEmpty() || words.first().compare(QStringLiteral("ArchStyleSheet"), Qt::CaseInsensitive) != 0) return false;
    QJsonObject req;
    QJsonArray styles;
    for (int i = 1; i < words.size(); ++i) {
        const QString key = words[i].section(u'=', 0, 0), value = words[i].section(u'=', 1);
        if (key.compare(QStringLiteral("Styles"), Qt::CaseInsensitive) == 0 || key.compare(QStringLiteral("Style"), Qt::CaseInsensitive) == 0) {
            for (const std::string& s : splitStyles(value)) styles.append(q(s));
        } else if (key.compare(QStringLiteral("Detail"), Qt::CaseInsensitive) == 0) {
            req["detail"] = value.toLower();
        } else if (key.compare(QStringLiteral("View"), Qt::CaseInsensitive) == 0) {
            req["view"] = value.toLower();
        } else if (key.compare(QStringLiteral("Export"), Qt::CaseInsensitive) == 0) {
            req["export"] = words.mid(i).join(u' ').section(u'=', 1);  // a path may hold spaces: the rest of the line
            break;
        } else {
            say(qtr("ArchStyleSheet: unknown input %1 (Styles=a,b,c Detail=Simple|Full|Mass View=Axon|Plan Export=path).", words[i]));
            return true;
        }
    }
    // Without Export= the Architectural style window (the user, 2026-11-29: choosing there, not on the command line).
    if (!req.contains(QStringLiteral("export"))) {
        std::vector<std::string> ids;
        for (const auto& v : styles) ids.push_back(v.toString().toStdString());
        showArchStyleWindow(ids);
        say(qtr("ArchStyleSheet: the Architectural style window. Tick styles on the left (up to 8) to compare them on the "
                "selected masses, then Build in the model."));
        return true;
    }
    if (!styles.isEmpty()) req["styles"] = styles;
    req["image"] = false;
    req["window"] = !req.contains(QStringLiteral("export"));
    const QJsonObject r = styleSheetRequest(req);
    if (!r.value(QStringLiteral("ok")).toBool()) {
        say(qtr("ArchStyleSheet: %1", r.value(QStringLiteral("error")).toString()));
        return true;
    }
    say(r.value(QStringLiteral("text")).toString());
    return true;
}

void MainWindow::showArchStyleWindow(const std::vector<std::string>& styles)
{
    if (!m_archStyleWindow) {
        ArchStyleWindow::Hooks h;
        // Card 65A: the masses a preview is built on (the window builds it on a thread of its own): the selected closed
        // solids, else the sample slab.
        h.masses = [this] {
            ArchStyleWindow::Masses ms;
            double height = 0;
            ms.list = massesOf(m_doc, {}, height);
            ms.unitsPerMetre = ON::UnitScale(ON::LengthUnitSystem::Meters, m_doc.units());
            if (ms.list.empty()) {
                if (ON_Brep* b = sampleMass(1 / ms.unitsPerMetre)) ms.list.push_back(std::shared_ptr<const ON_Geometry>(b));
                ms.what = qtr("the sample slab, 30 x 18 x 12 m (nothing selected)");
            } else {
                ms.what = qtr("%1 selected mass(es)", int(ms.list.size()));
            }
            if (ms.unitsPerMetre != 1 && ms.unitsPerMetre != 1000) {
                ms.list.clear();
                ms.error = qtr("A preview is built in metres or millimetres: this model is in other units (Build in the model works in any).");
            }
            return ms;
        };
        // Card 65C: with the window's "Mass: Keep / Regroup by style" (ArchStyle Typology=). Card 65F: the options are the
        // window's composed style ("Style=x Mix=y:0.3 Work=A_Work Strength=70").
        auto runIt = [this](const std::string& options, bool regroup) -> QString {
            if (m_runner.active()) return qtr("%1 is still running: finish it first.", QString::fromStdString(m_runner.runningName()));
            double height = 0;
            if (massesOf(m_doc, {}, height).empty()) {
                const double mpu = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
                std::unique_ptr<ON_Brep> b(sampleMass(mpu));
                if (!b) return qtr("The sample mass could not be made.");
                m_doc.beginUndo("Sample mass");
                const dn::ObjectId mass = m_doc.add(*b, m_doc.currentLayer());
                m_doc.endUndo();
                m_doc.setSelection({mass});
            }
            m_runner.start("ArchStyle", options + (regroup ? " Typology=Regroup" : " Typology=Keep"));
            runZoom(QStringLiteral("view.zoom.zoom_extents_all"));  // the building in sight in every view
            return regroup ? qtr("Built in the model with ArchStyle %1 Typology=Regroup: the masses laid out by its type, the originals kept on the "
                                 "layer Original masses (Undo takes it back).",
                                 q(options))
                           : qtr("Built in the model with ArchStyle %1 (Undo takes it back).", q(options));
        };
        auto buildIt = [runIt](const std::string& id, bool regroup) { return runIt("Style=" + id, regroup); };
        h.build = [buildIt](const std::string& id) { return buildIt(id, false); };
        h.buildWith = buildIt;
        h.buildOptions = runIt;  // card 65F
        h.selectionKey = [this] {
            QStringList k;
            for (dn::ObjectId id : m_doc.selected()) k << QString::number(qint64(id));
            return k.join(u',');
        };
        m_archStyleWindow = new ArchStyleWindow(this, std::move(h));
    }
    m_archStyleWindow->show();
    m_archStyleWindow->raise();
    m_archStyleWindow->activateWindow();
    m_archStyleWindow->showStyles(styles);
}

// ---- card 61A (docs/commands/batch61_form_styles.md): intent op=form_style. The solid made again in a form language by
// the move executor (core/FormMoves.h), each operation its own undo step; dry_run on a copy.
QJsonObject MainWindow::formStyleRequest(const QJsonObject& req)
{
    if (m_runner.active())
        return fail(QStringLiteral("%1 is running: finish or cancel it first (send_input key=Escape).").arg(QString::fromStdString(m_runner.runningName())));
    const dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble(0));
    const dn::Object* o = m_doc.find(id);
    if (!o || !o->geometry) return fail(QStringLiteral("no object with id %1 (get_scene lists them).").arg(qint64(id)));
    if (!ON_Brep::Cast(o->geometry.get()) && !ON_Extrusion::Cast(o->geometry.get()) && !ON_SubD::Cast(o->geometry.get()))
        return fail(QStringLiteral("object %1 is not a polysurface or a SubD base: form languages work on solids (a box, a cylinder, a closed polysurface) and on a "
                                   "base made the base-surface way (a SectionCage SubD: get_guide topic=base_surface).").arg(qint64(id)));
    const QJsonValue sv = req.value(QStringLiteral("style"));
    std::string styleText = sv.isObject() ? QJsonDocument(sv.toObject()).toJson(QJsonDocument::Compact).toStdString() : sv.toString().trimmed().toStdString();
    std::string mixText = req.value(QStringLiteral("mix")).toString().toStdString();
    dn::json::Value params = dn::json::Value::object();
    if (req.value(QStringLiteral("params")).isObject())
        if (const auto v = dn::json::parse(QJsonDocument(req.value(QStringLiteral("params")).toObject()).toJson(QJsonDocument::Compact).toStdString())) params = *v;
    int steps = req.contains(QStringLiteral("steps")) ? req.value(QStringLiteral("steps")).toInt(-1) : -1;
    // A result of an earlier run: its own settings unless new ones are given.
    dn::form::RunRecord rec;
    const bool rerun = dn::form::runRecordOf(m_doc, id, rec);
    if (rerun) {
        if (styleText.empty()) styleText = rec.style;
        if (!req.contains(QStringLiteral("mix"))) mixText = rec.mix;
        if (!req.contains(QStringLiteral("params"))) params = rec.params;
        if (!req.contains(QStringLiteral("steps"))) steps = rec.steps;
    }
    if (styleText.empty()) return fail(QStringLiteral("give style= (a form language's name, or one written as JSON; describe_style kind=form lists them)."));
    const dn::style::Library& lib = dn::style::forms();
    dn::json::Value style;
    std::string why;
    if (!lib.resolve(styleText, style, why)) return fail(q(why) + QLatin1Char('.'));
    if (!mixText.empty()) {
        dn::style::Mix m;
        dn::json::Value mixed;
        if (!lib.readMix(mixText, m, why) || !lib.mix(style, m, mixed, why)) return fail(q(why) + QLatin1Char('.'));
        style = mixed;
    }
    dn::form::ApplyOptions opt;
    opt.styleText = styleText;
    opt.mixText = mixText;
    opt.keepSource = req.value(QStringLiteral("keep_shape")).toBool(false);
    opt.undoPrefix = "[AI] ";
    opt.run.params = params;
    opt.run.upTo = steps;
    opt.run.tol = m_doc.absoluteTolerance();
    opt.run.units = m_doc.units();
    const QString name = q(dn::style::text(style, "about", "name", style.str("id", "own")));
    if (req.value(QStringLiteral("dry_run")).toBool(false)) {
        dn::json::Value ops;
        if (!dn::form::opsOf(style, params, ops, why)) return fail(q(why) + QLatin1Char('.'));
        dn::form::RunOptions dry = opt.run;
        dry.loops = dn::form::baseLoopsOf(m_doc, id);  // card FORMUSE: a SectionCage base's named loops and spec
        for (const auto& [k, v] : o->userStrings)
            if (k == "SectionCage") dry.cageSpec = v;
        const dn::form::MovesRun run = dn::form::runMoves(*o->geometry, ops, style, dry);
        if (!run.error.empty()) return fail(q(run.error) + QLatin1Char('.'));
        const QString text = QStringLiteral("dry run: form_style %1 on %2 would do %3 of %4 steps; done on a copy, the model and the undo history are as they were.\n")
                                 .arg(name)
                                 .arg(qint64(id))
                                 .arg(run.done())
                                 .arg(run.steps.size()) +
                             q(run.report(true)) + q(dn::form::styleFit(*run.result, style, opt.run.tol).text());
        return {{"ok", true}, {"text", text}};
    }
    const dn::form::ApplyResult r = dn::form::applyToDocument(m_doc, id, style, opt);
    if (!r.why.empty()) return fail(q(r.why) + QLatin1Char('.'));
    const dn::Object* res = m_doc.find(r.result);
    QString text = QStringLiteral("form_style %1%2: %3 of %4 steps done; %5 undo steps (the first adds the result, then one an operation: undo takes them back one "
                                  "by one); the result is object %6%7.\n")
                       .arg(name, rerun ? QStringLiteral(" (made again from its hidden shape)") : QString())
                       .arg(r.run.done())
                       .arg(r.run.steps.size())
                       .arg(r.undoSteps)
                       .arg(qint64(r.result))
                       .arg(rerun || opt.keepSource ? QString() : QStringLiteral(", the shape %1 is hidden").arg(qint64(id)));
    text += q(r.run.report(true));
    if (res) text += q(dn::form::styleFit(*res->geometry, style, opt.run.tol).text());
    text += q(r.baseText);  // card FORMUSE: on a base, its likeness to the base and the named loops kept
    if (!r.baseText.empty())
        text += QStringLiteral("On a base: check ids=[%1] checks=[\"likeness\"] against=[%2] compares it with the base in every view.\n").arg(qint64(r.result)).arg(qint64(id));
    text += QStringLiteral("Again with changes: intent op=form_style id=%1 params={\"<step>\": {...}} (or steps=N); check ids=[%1] checks=[\"style_fit\"] style=%2.")
                .arg(qint64(r.result))
                .arg(q(style.str("id", "...")));
    return {{"ok", true}, {"text", text}, {"result", qint64(r.result)}};
}
