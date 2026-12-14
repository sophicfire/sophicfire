// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51D (docs/commands/batch51_light_bim.md, "51D 活的图解视图"): live diagram views in the main window. The Diagram
// Views window (src/DiagramViewsWindow.h), the DiagramViews command, and MCP's diagram op=view.
//   DiagramViews                                   the window
//   DiagramViews Show=<view or sheet>              the window, showing that one
//   DiagramViews New=Plan|Section|Axon|Elevation|Steps|Analysis|Schedule|Structure|Options [Name=...] [Level=3F]
//                [Style=...] [Facing=South|North|East|West] [Hidden=None|Light|Style]
//   DiagramViews List                              the views and sheets on the command line
//   DiagramViews Name=<view or sheet> Export=/path/file.svg|.pdf|.png   written straight away, no window
// Options are read per run (nothing is remembered).
#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

#include "DiagramPaint.h"
#include "ControlServer.h"
#include "DiagramViewsWindow.h"
#include "Language.h"
#include "MainWindow.h"
#include "ViewportWidget.h"
#include "core/DiagramViews.h"
#include "core/Document.h"

namespace dv = dn::dviews;

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }
QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }

QJsonArray strings(const std::vector<std::string>& v)
{
    QJsonArray a;
    for (const auto& s : v) a.append(qs(s));
    return a;
}

dn::json::Value toCore(const QJsonValue& v)
{
    const QByteArray text = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    const auto parsed = dn::json::parse(text.toStdString());
    return parsed && parsed->isArray() && !parsed->items.empty() ? parsed->items.front() : dn::json::Value();
}

QJsonValue toQt(const dn::json::Value& v)
{
    const QJsonDocument d = QJsonDocument::fromJson(QByteArray::fromStdString("[" + dn::json::write(v) + "]"));
    return d.array().isEmpty() ? QJsonValue() : d.array().at(0);
}

}  // namespace

dn::dviews::Sources MainWindow::diagramViewSources()
{
    dv::Sources s;
    s.analysis = [this](const dv::View& v, std::string* why) {
        QString w;
        const int view = v.look == "plan" ? 1 : v.look == "axon" ? 0 : -1;
        dn::DiagramSheet sh = diagramAnalysisSheet(view, false, &w);
        if (why) *why = w.toStdString();
        return sh;
    };
    return s;
}

void MainWindow::openDiagramViews(const QString& select)
{
    if (!m_diagramViews) {
        DiagramViewsWindow::Hooks h;
        h.sources = [this] { return diagramViewSources(); };
        h.viewportFrom = [this]() -> ON_3dVector {
            ViewportWidget* vp = activeViewport();
            if (!vp) return ON_3dVector::UnsetVector;
            return -vp->make2DView().forward;
        };
        h.selectedLine = [this]() -> std::optional<std::array<ON_3dPoint, 2>> {
            const auto sel = m_doc.selected();
            if (sel.size() != 1) return std::nullopt;
            const dn::Object* o = m_doc.find(sel.front());
            const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c || c->IsClosed()) return std::nullopt;
            const ON_3dPoint a = c->PointAtStart(), b = c->PointAtEnd();
            if (a.DistanceTo(b) <= m_doc.absoluteTolerance()) return std::nullopt;
            return std::array<ON_3dPoint, 2>{a, b};
        };
        h.busy = [this] { return m_runner.active() || m_doc.recording(); };
        h.say = [this](const QString& t) { say(t); };
        m_diagramViews = new DiagramViewsWindow(this, m_doc, h);
    }
    if (!select.isEmpty()) m_diagramViews->select(select);
    // Shown after the request that asked for it is answered (a window shown during a request answers it as "opened").
    auto show = [w = m_diagramViews] {
        if (!w) return;
        w->show();
        w->raise();
        w->activateWindow();
    };
    if (m_control && m_control->answering()) QTimer::singleShot(0, this, show);
    else show();
}

void MainWindow::diagramViewsDocChanged()
{
    if (m_loading) return;
    if (m_diagramViews) m_diagramViews->documentChanged();
}

bool MainWindow::runDiagramViewsCommand(const QString& text)
{
    const QStringList words = text.split(u' ', Qt::SkipEmptyParts);
    if (words.isEmpty() || words.first().compare(QStringLiteral("DiagramViews"), Qt::CaseInsensitive) != 0) return false;
    QString show, name, exportPath, level, style, facing, hidden;
    std::optional<dv::Kind> kind;
    bool list = false;
    for (int i = 1; i < words.size(); ++i) {
        const QString w = words[i];
        const QString key = w.section(u'=', 0, 0), value = w.section(u'=', 1);
        auto is = [&](const char* k) { return key.compare(QLatin1String(k), Qt::CaseInsensitive) == 0; };
        if (w.compare(QStringLiteral("List"), Qt::CaseInsensitive) == 0) list = true;
        else if (is("Show")) show = value;
        else if (is("Name")) name = value;
        else if (is("Level")) level = value;
        else if (is("Style")) style = value;
        else if (is("Facing")) facing = value.toLower();
        else if (is("Hidden")) hidden = value.toLower();
        else if (is("New")) {
            kind = dv::kindFromName(value.toStdString());
            if (!kind) {
                QStringList all;
                for (const auto& n : dv::kindNames()) all << qs(n);
                say(qtr("DiagramViews: New is one of %1.", all.join(QStringLiteral(", "))));
                return true;
            }
        } else if (is("Export")) {
            exportPath = words.mid(i).join(u' ').section(u'=', 1);  // a path may hold spaces: the rest of the line
            break;
        } else {
            say(qtr("DiagramViews: %1 is not an option here (Show=, New=, Name=, Level=, Style=, Facing=, Hidden=, List, Export=).", w));
            return true;
        }
    }
    dv::Set set = dv::read(m_doc);
    if (list) {
        QStringList lines;
        for (const auto& v : set.views) lines << qs(dv::describe(v));
        for (const auto& s : set.sheets) lines << qs(dv::describe(s));
        say(lines.isEmpty() ? qtr("DiagramViews: no views yet (DiagramViews New=Plan Level=3F makes one).")
                            : qtr("DiagramViews: %1", lines.join(QStringLiteral("; "))));
        return true;
    }
    if (kind) {
        dv::View v;
        v.kind = *kind;
        const std::string t = dv::kindTitle(*kind);
        v.name = dv::freeName(set, name.isEmpty() ? t.substr(t.find("  ") + 2) : name.toStdString());
        v.level = level.toStdString();
        if (v.kind == dv::Kind::Plan && v.level.empty()) {
            const auto fl = dv::floors(m_doc);
            if (!fl.empty()) v.level = fl.front().first;
        }
        v.style = style.toStdString();
        if (!facing.isEmpty()) v.facing = facing.toStdString();
        if (!hidden.isEmpty()) {
            if (hidden != u"none" && hidden != u"light" && hidden != u"style") {
                say(qtr("DiagramViews: Hidden is None, Light or Style."));
                return true;
            }
            v.hidden = hidden.toStdString();
        }
        if (v.kind == dv::Kind::Axon)
            if (ViewportWidget* vp = activeViewport()) {
                const ON_3dVector from = -vp->make2DView().forward;
                if (from.IsValid() && std::abs(from.z) > 0.05) v.from = from;
            }
        set.views.push_back(v);
        dv::store(m_doc, set, "New diagram view");
        say(qtr("DiagramViews: %1 made; it is drawn again a second after the model stops changing.", qs(dv::describe(v))));
        if (exportPath.isEmpty()) {
            openDiagramViews(qs(v.name));
            return true;
        }
        name = qs(v.name);
    }
    if (!exportPath.isEmpty()) {
        if (name.isEmpty() && set.views.size() + set.sheets.size() == 1)
            name = qs(set.views.empty() ? set.sheets.front().name : set.views.front().name);
        const int vi = set.findView(name.toStdString()), si = set.findSheet(name.toStdString());
        if (vi < 0 && si < 0) {
            say(qtr("DiagramViews: no view or sheet named %1 (DiagramViews List names them).", name));
            return true;
        }
        const dv::Drawn d = vi >= 0 ? dv::draw(m_doc, set.views[size_t(vi)], diagramViewSources())
                                    : dv::drawSheet(m_doc, set, set.sheets[size_t(si)], diagramViewSources());
        QString why;
        if (!writeDiagramFile(d.sheet, exportPath, &why)) {
            say(qtr("DiagramViews: %1 was not written: %2", QFileInfo(exportPath).fileName(), why));
            return true;
        }
        say(qtr("DiagramViews: %1 written to %2.", name, exportPath));
        return true;
    }
    openDiagramViews(show);
    if (!show.isEmpty() && set.findView(show.toStdString()) < 0 && set.findSheet(show.toStdString()) < 0)
        say(qtr("DiagramViews: no view or sheet named %1 (DiagramViews List names them).", show));
    return true;
}

// ---- MCP: diagram op=view
QJsonObject MainWindow::mcpDiagramViewRequest(const QJsonObject& req)
{
    const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("list")).toLower();
    const QStringList actions = {QStringLiteral("list"), QStringLiteral("create"), QStringLiteral("change"), QStringLiteral("delete"),
                                 QStringLiteral("draw"), QStringLiteral("export"), QStringLiteral("show")};
    if (!actions.contains(action)) return fail(QStringLiteral("op=view: action is list, create, change, delete, draw, export or show."));
    dv::Set set = dv::read(m_doc);
    const QString name = req.value(QStringLiteral("name")).toString().trimmed();
    auto listing = [&] {
        QJsonArray views, sheets;
        for (const auto& v : set.views) {
            QJsonObject o = toQt(dv::viewJson(v)).toObject();
            o["about"] = qs(dv::describe(v));
            views.append(o);
        }
        for (const auto& s : set.sheets) sheets.append(toQt(dv::sheetJson(s)));
        QJsonArray floors;
        for (const auto& [label, z] : dv::floors(m_doc)) floors.append(QJsonObject{{"label", qs(label)}, {"z", z}});
        return QJsonObject{{"views", views}, {"sheets", sheets}, {"floors", floors}};
    };
    auto drawnJson = [&](const dv::Drawn& d, bool image) {
        QJsonObject o{{"width", d.sheet.width}, {"height", d.sheet.height}, {"tiles", int(d.sheet.tiles.size())},
                      {"notes", strings(d.notes)}, {"problems", strings(d.problems)}, {"numbers", strings(d.numbers)}};
        if (image) {
            const double scale = std::clamp(req.value(QStringLiteral("image_scale")).toDouble(std::clamp(900.0 / std::max(1.0, d.sheet.width), 0.5, 2.0)), 0.25, 3.0);
            QByteArray png;
            QBuffer buf(&png);
            buf.open(QIODevice::WriteOnly);
            diagramImage(d.sheet, scale).save(&buf, "PNG");
            o["png"] = QString::fromLatin1(png.toBase64());
        }
        return o;
    };
    auto drawOne = [&](const QString& n, dv::Drawn& out) {
        const int vi = set.findView(n.toStdString()), si = set.findSheet(n.toStdString());
        if (vi < 0 && si < 0) return false;
        out = vi >= 0 ? dv::draw(m_doc, set.views[size_t(vi)], diagramViewSources()) : dv::drawSheet(m_doc, set, set.sheets[size_t(si)], diagramViewSources());
        return true;
    };
    if (action == u"list") {
        QJsonObject o = listing();
        o["ok"] = true;
        return o;
    }
    if (action == u"create" || action == u"change") {
        const bool isSheet = req.contains(QStringLiteral("sheet"));
        if (!isSheet && !req.value(QStringLiteral("view")).isObject())
            return fail(QStringLiteral("op=view action=%1: give view={name, kind, ...} or sheet={name, views, ...}.").arg(action));
        std::string why;
        QString made;
        if (isSheet) {
            if (!req.value(QStringLiteral("sheet")).isObject()) return fail(QStringLiteral("sheet is an object {name, views, title, caption, columns}."));
            dv::Sheet s;
            int at = -1;
            const QString target = action == u"change" ? (name.isEmpty() ? req.value(QStringLiteral("sheet")).toObject().value(QStringLiteral("name")).toString() : name) : QString();
            if (action == u"change") {
                at = set.findSheet(target.toStdString());
                if (at < 0) return fail(QStringLiteral("op=view: no sheet named %1.").arg(target));
                s = set.sheets[size_t(at)];
            }
            if (!dv::parseSheet(toCore(req.value(QStringLiteral("sheet"))), s, &why)) return fail(qs(why));
            if (s.name.empty()) return fail(QStringLiteral("sheet: give it a name."));
            const int clashV = set.findView(s.name), clashS = set.findSheet(s.name);
            if (clashV >= 0 || (clashS >= 0 && clashS != at)) return fail(QStringLiteral("op=view: %1 is taken (a view or sheet has that name).").arg(qs(s.name)));
            QStringList missing;
            for (const auto& v : s.views)
                if (set.findView(v) < 0) missing << qs(v);
            if (!missing.isEmpty()) return fail(QStringLiteral("sheet: no view named %1 (make the views first).").arg(missing.join(QStringLiteral(", "))));
            if (at >= 0) set.sheets[size_t(at)] = s;
            else set.sheets.push_back(s);
            made = qs(s.name);
        } else {
            dv::View v;
            int at = -1;
            const QString target = action == u"change" ? (name.isEmpty() ? req.value(QStringLiteral("view")).toObject().value(QStringLiteral("name")).toString() : name) : QString();
            if (action == u"change") {
                at = set.findView(target.toStdString());
                if (at < 0) return fail(QStringLiteral("op=view: no view named %1.").arg(target));
                v = set.views[size_t(at)];
            }
            const std::string oldName = v.name;
            if (!dv::parseView(toCore(req.value(QStringLiteral("view"))), v, &why)) return fail(qs(why));
            if (v.name.empty()) return fail(QStringLiteral("view: give it a name (\"三层平面功能\")."));
            const int clashV = set.findView(v.name), clashS = set.findSheet(v.name);
            if (clashS >= 0 || (clashV >= 0 && clashV != at)) return fail(QStringLiteral("op=view: %1 is taken (a view or sheet has that name).").arg(qs(v.name)));
            if (!v.style.empty() && !dn::findDiagramStyle(v.style)) {
                QStringList all;
                for (const dn::DiagramStyle* st : dn::allDiagramStyles()) all << qs(st->id);
                return fail(QStringLiteral("view: no style %1; the styles are %2.").arg(qs(v.style), all.join(QStringLiteral(", "))));
            }
            if (at >= 0) {
                set.views[size_t(at)] = v;
                for (auto& s : set.sheets)
                    for (auto& n : s.views)
                        if (n == oldName) n = v.name;  // sheets follow a renamed view
            } else {
                set.views.push_back(v);
            }
            made = qs(v.name);
        }
        dv::store(m_doc, set, action == u"create" ? "New diagram view" : "Diagram view");
        say(QStringLiteral("[AI] ") + qtr("Diagram views: %1 %2.", made, action == u"create" ? qtr("made") : qtr("changed")));
        if (m_diagramViews && m_diagramViews->isVisible()) m_diagramViews->select(made);
        QJsonObject o = listing();
        o["ok"] = true;
        o["name"] = made;
        dv::Drawn d;
        if (req.value(QStringLiteral("image")).toBool(true) && drawOne(made, d)) o["drawn"] = drawnJson(d, true);
        return o;
    }
    if (action == u"delete") {
        const int vi = set.findView(name.toStdString()), si = set.findSheet(name.toStdString());
        if (vi < 0 && si < 0) return fail(QStringLiteral("op=view: no view or sheet named %1.").arg(name));
        if (vi >= 0) {
            for (auto& s : set.sheets) s.views.erase(std::remove(s.views.begin(), s.views.end(), set.views[size_t(vi)].name), s.views.end());
            set.views.erase(set.views.begin() + vi);
        } else {
            set.sheets.erase(set.sheets.begin() + si);
        }
        dv::store(m_doc, set, "Delete diagram view");
        say(QStringLiteral("[AI] ") + qtr("Diagram views: %1 deleted (undo brings it back).", name));
        QJsonObject o = listing();
        o["ok"] = true;
        return o;
    }
    if (action == u"draw" || action == u"show") {
        if (name.isEmpty()) return fail(QStringLiteral("op=view action=%1: name= a view or sheet.").arg(action));
        dv::Drawn d;
        if (!drawOne(name, d)) return fail(QStringLiteral("op=view: no view or sheet named %1.").arg(name));
        if (action == u"show") openDiagramViews(name);
        QJsonObject o{{"ok", true}, {"name", name}, {"drawn", drawnJson(d, req.value(QStringLiteral("image")).toBool(true))}};
        return o;
    }
    // export: one (name + path) or several (names + folder [+ suffix] [+ format]).
    QStringList names;
    for (const auto& v : req.value(QStringLiteral("names")).toArray()) names << v.toString();
    if (names.isEmpty() && !name.isEmpty()) names << name;
    if (names.isEmpty()) return fail(QStringLiteral("op=view action=export: name= (with path=) or names=[...] (with folder=)."));
    const QString path = req.value(QStringLiteral("path")).toString().trimmed();
    const QString folder = req.value(QStringLiteral("folder")).toString().trimmed();
    const QString suffix = req.value(QStringLiteral("suffix")).toString();
    const QString format = req.value(QStringLiteral("format")).toString(QStringLiteral("png")).toLower();
    if (format != u"png" && format != u"svg" && format != u"pdf") return fail(QStringLiteral("format is png, svg or pdf."));
    if (names.size() == 1 && !path.isEmpty()) {
        if (!QFileInfo(path).isAbsolute()) return fail(QStringLiteral("export: give the file's whole path (/folder/view.png)."));
    } else {
        if (folder.isEmpty() || !QFileInfo(folder).isAbsolute()) return fail(QStringLiteral("export: several names go to folder= (a whole path); each file is <name><suffix>.<format>."));
        QDir().mkpath(folder);
    }
    QJsonArray written;
    QJsonObject drawn;
    for (const QString& n : names) {
        dv::Drawn d;
        if (!drawOne(n, d)) return fail(QStringLiteral("op=view: no view or sheet named %1.").arg(n));
        QString file = names.size() == 1 && !path.isEmpty() ? path : QDir(folder).filePath(QString(n).replace(u'/', u'_') + suffix + QLatin1Char('.') + format);
        QString why;
        if (!writeDiagramFile(d.sheet, file, &why)) return fail(QStringLiteral("export: %1 was not written: %2").arg(file, why));
        written.append(file);
        drawn[n] = drawnJson(d, false);
    }
    say(QStringLiteral("[AI] ") + qtr("Diagram views: %1 written.", names.join(QStringLiteral(", "))));
    return QJsonObject{{"ok", true}, {"exported", written}, {"drawn", drawn}};
}

// Tests and pictures (control socket cmd diagram_views_ui, not offered through MCP): open the window on a view, grab it,
// how many times it has drawn, close it.
QJsonObject MainWindow::diagramViewsUiRequest(const QJsonObject& req)
{
    if (req.value(QStringLiteral("close")).toBool() && !req.contains(QStringLiteral("grab"))) {
        if (m_diagramViews) m_diagramViews->hide();
        return {{"ok", true}};
    }
    openDiagramViews(req.value(QStringLiteral("select")).toString());
    if (req.contains(QStringLiteral("width")))
        m_diagramViews->resize(req.value(QStringLiteral("width")).toInt(1240), req.value(QStringLiteral("height")).toInt(820));
    QJsonObject o{{"ok", true}, {"redraws", m_diagramViews->redraws()}, {"current", m_diagramViews->current()},
                  {"width", m_diagramViews->sheet().width}, {"height", m_diagramViews->sheet().height}};
    QJsonArray numbers;
    for (const auto& n : m_diagramViews->drawn().numbers) numbers.append(qs(n));
    o["numbers"] = numbers;
    const QString file = req.value(QStringLiteral("grab")).toString();
    if (!file.isEmpty()) o["saved"] = m_diagramViews->grab().save(file);
    if (req.value(QStringLiteral("close")).toBool()) m_diagramViews->hide();
    return o;
}
