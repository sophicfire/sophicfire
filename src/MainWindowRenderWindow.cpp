// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-RENDER (docs/commands/render_window.md): the RenderWindow command and MCP's render_window tool on the
// window's side (cmd "render_window").
//   RenderWindow                         the render window (one: raised again when it is open)
//   render_window op=open [scene= | code=] | set_scene code= | get_scene | screenshot [width= height=] |
//                 camera follow= | view= | save_image path= [width= height=] | record path= [seconds= fps= width= height=] |
//                 status | close
// open, get_scene, screenshot, camera, status and close only look (any permission); set_scene changes the document's
// scene, one undo step (Modeling); save_image and record write files (Full, the user asked as for export).
#include <QBuffer>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScreen>
#include <QTimer>

#include <algorithm>
#include <cmath>

#include "Language.h"
#include "MainWindow.h"
#include "PresentationBoard.h"
#include "RenderShowPanel.h"
#include "RenderWebView.h"
#include "RenderWindow.h"
#include <QScopedValueRollback>
#include "ViewportWidget.h"
#include "core/NamedItems.h"
#include "core/MaterialLibrary.h"
#include "core/RenderScene.h"
#include "core/RenderPhysics.h"
#include "core/RenderSceneGeom.h"
#include "core/RenderShow.h"
#include "core/LayerTools.h"
#include "core/NamedViews.h"

namespace {

QJsonObject failed(const QString& why) { return {{"ok", false}, {"error", why}}; }  // i18n: as is (for the AI client)
QString tierWord(int t) { return t <= 0 ? QStringLiteral("Read") : t == 1 ? QStringLiteral("Modeling") : QStringLiteral("Full"); }

// The file a request writes: a whole path in a folder that is there, `ext` added when it has none.
QString outputPath(const QJsonObject& req, const QString& ext, QString* why)
{
    QString path = req.value(QStringLiteral("path")).toString().trimmed();
    if (path.size() > 1 && path.startsWith(u'"') && path.endsWith(u'"')) path = path.mid(1, path.size() - 2);
    if (path.startsWith(QStringLiteral("~/"))) path = QDir::home().filePath(path.mid(2));
    QFileInfo fi(path);
    if (path.isEmpty() || !fi.isAbsolute()) {
        *why = QStringLiteral("render_window takes path, the file's whole path (\"/Users/me/renders/view.%1\"), not \"%2\".").arg(ext, path);
        return {};
    }
    if (fi.suffix().isEmpty()) path += u'.' + ext;
    else if (fi.suffix().toLower() != ext) {
        *why = QStringLiteral("This writes .%1, not .%2.").arg(ext, fi.suffix());
        return {};
    }
    if (!QFileInfo(QFileInfo(path).absolutePath()).isDir()) {
        *why = QStringLiteral("There is no folder %1.").arg(QFileInfo(path).absolutePath());
        return {};
    }
    return path;
}

// op=show action=export path=: a .pdf (card SHOW-BOARD: the storyboard sheets) or a .mp4.
QString showExportType(const QJsonObject& req)
{
    return req.value(QStringLiteral("path")).toString().trimmed().endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive) ? QStringLiteral("pdf")
                                                                                                                       : QStringLiteral("mp4");
}

QString sceneResultText(const QJsonObject& r)
{
    const QJsonObject e = r.value(QStringLiteral("error")).toObject();
    if (r.value(QStringLiteral("ok")).toBool() || e.isEmpty()) return QStringLiteral("no errors");
    const int line = e.value(QStringLiteral("line")).toInt();
    return line > 0 ? QStringLiteral("error at line %1: %2").arg(line).arg(e.value(QStringLiteral("text")).toString())
                    : QStringLiteral("error: %1").arg(e.value(QStringLiteral("text")).toString());
}

}  // namespace

bool MainWindow::runRenderWindowCommand(const QString& text)
{
    const QString t = text.trimmed();
    if (t.section(u' ', 0, 0).compare(QStringLiteral("RenderWindow"), Qt::CaseInsensitive) != 0) return false;
    if (!RenderWebView::available()) {
        say(RenderWebView::unavailableText());
        return true;
    }
    if (headless()) {
        say(qtr("RenderWindow: the render window is not opened in a program run without windows."));
        return true;
    }
    showRenderWindow();
    // The scene by its name (Studio, Night ...), not the first line of its code (an import line said nothing; the user, 2026-12-16).
    say(qtr("RenderWindow: scene %1. Scenes, Follow viewport, Save Image and Record Video are in its toolbar.").arg(RenderWindow::shownSceneLabel(m_doc)));
    return true;
}

RenderWindow* MainWindow::showRenderWindow()
{
    if (!m_renderWindow) {
        RenderWindow::Hooks h;
        h.camera = [this]() -> std::optional<dn::render::Camera> {
            ViewportWidget* vp = activeViewport();
            if (!vp) return std::nullopt;
            const double s = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
            const ON_3dmView view = vp->namedView();
            if (view.m_vp.IsParallelProjection()) return dn::render::pageCamera(view, s);
            ON_3dPoint eye;
            ON_3dVector forward, up;
            double focal = 0;
            vp->cameraFrame(eye, forward, up, focal);
            const double dist = std::max(eye.DistanceTo(vp->targetPoint()), 1e-6);
            return dn::render::pageCamera(eye, eye + forward * dist, up, false, vp->lensLength(), 0, vp->width(), vp->height(), s);
        };
        h.setScene = [this](const QString& scene) {
            // From the window: a scene chosen, or a built-in one changed there (its environment panel).
            setRenderScene(scene, QString::fromStdString(dn::render::builtinScene(dn::render::documentScene(m_doc))));
        };
        h.removeScene = [this] {
            if (!dn::render::removeOwnScene(m_doc, "Remove render scene")) return;
            setWindowModified(true);
            say(qtr("Render Window: the scene is taken out of the document; Undo brings it back."));
        };
        h.say = [this](const QString& line) { say(line); };
        h.docFolder = [this] { return documentFolder(); };
        h.setEnvironment = [this](const QString& path, double intensity, double rotation, bool background) {
            const QString said = setRenderEnvironment(path, intensity, rotation, background);
            if (!said.isEmpty()) say(said);
            if (m_renderWindow) m_renderWindow->reloadScene(20000);
        };
        h.setShow = [this](const dn::render::Show& s, const QString& undo) {
            m_doc.changeDocumentText(dn::render::kShowKey, dn::render::showJson(s), undo.toStdString());
            setWindowModified(true);
        };
        h.addView = [this](const QJsonObject& cam) { return addNamedViewFromPage(cam); };
        // Card THREE-PHYS: what stays fixed (the selection), and the result kept.
        h.selected = [this] { return m_doc.selected(); };
        h.bakePhysics = [this](const QJsonArray& moved, const QString& layer, bool hide, QString* why) { return bakeRenderPhysics(moved, layer, hide, why); };
        h.moveObjects = [this](const QJsonArray& ids, const QJsonArray& matrix, const QString& name, QString* why) { return moveRenderObjects(ids, matrix, name, why); };
        // Card SCENE-GEOM: the scene's forms added to the model.
        h.addSceneForms = [this](const QJsonArray& forms, const QString& tag, QString* why) { return addRenderSceneForms(forms, tag, why); };
        // Card SHOW-BOARD: the stops as a storyboard, and the one chosen there and here the same.
        h.openBoard = [this] { showPresentationBoard(); };
        h.stopChosen = [this](int i) { if (m_presentationBoard) m_presentationBoard->setCurrent(i); };
        m_renderWindow = new RenderWindow(m_doc, h, this);
    }
    const bool opening = !m_renderWindow->isVisible();
    m_renderWindow->show();
    if (opening && !m_renderWindow->isMaximized() && !m_renderWindow->isFullScreen()) {
        // All of it on the screen: where the system first puts it, Windows leaves part of it outside.
        const QRect free = m_renderWindow->screen()->availableGeometry();
        const QRect f = m_renderWindow->frameGeometry();
        const QSize edge = f.size() - m_renderWindow->size();
        if (f.width() > free.width() || f.height() > free.height())
            m_renderWindow->resize(QSize(std::min(f.width(), free.width()), std::min(f.height(), free.height())) - edge);
        const QSize s = m_renderWindow->size() + edge;
        m_renderWindow->move(std::clamp(f.x(), free.x(), std::max(free.x(), free.x() + free.width() - s.width())),
                             std::clamp(f.y(), free.y(), std::max(free.y(), free.y() + free.height() - s.height())));
    }
    m_renderWindow->raise();
    m_renderWindow->activateWindow();
    return m_renderWindow;
}

void MainWindow::setRenderScene(const QString& scene, const QString& from)
{
    const QString builtin = QString::fromStdString(dn::render::builtinScene(scene.toStdString()));
    const std::string value = (builtin.isEmpty() ? scene : builtin).toStdString();
    if (dn::render::changeScene(m_doc, value, builtin.isEmpty() ? "Render scene" : "Render scene " + value, from.toStdString()))
        setWindowModified(true);
}

QString MainWindow::documentFolder() const { return m_path.isEmpty() ? QString() : QFileInfo(m_path).absolutePath(); }

QString MainWindow::setRenderEnvironment(const QString& path, double intensity, double rotation, bool background)
{
    const QString scene = QString::fromStdString(dn::render::documentScene(m_doc));
    const QString builtin = QString::fromStdString(dn::render::builtinScene(scene.toStdString()));
    const QString base = builtin.isEmpty() ? scene : RenderWindow::builtinSceneCode(builtin);
    const std::string line = path.isEmpty() ? std::string() : dn::render::environmentLine(path.toStdString(), intensity, rotation, background);
    const std::string code = dn::render::setEnvironmentLine(base.toStdString(), line);
    if (code == base.toStdString()) return {};
    dn::render::changeScene(m_doc, code, path.isEmpty() ? "Render no environment image" : "Render environment image", builtin.toStdString());
    setWindowModified(true);
    return path.isEmpty() ? qtr("Render Window: no environment image (the scene's own light).")
                          : qtr("Render Window: environment image %1 (intensity %2, turned %3 degrees%4).")
                                .arg(QFileInfo(path).fileName()).arg(intensity).arg(rotation)
                                .arg(background ? qtr(", also the background") : QString());
}

std::optional<QJsonObject> MainWindow::mcpRenderWindowGate(const QJsonObject& req, int tier)
{
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("status")).toLower();
    if (op == u"set_scene" || op == u"material" || op == u"environment" || (op == u"open" && req.contains(QStringLiteral("code"))) ||
        (op == u"open" && req.contains(QStringLiteral("scene")))) {
        if (tier >= 1) return std::nullopt;
        return failed(QStringLiteral("render_window op=%1 changes the document's scene: Sophicfire gives this MCP client Read Only permission (the user "
                                     "can change it in Sophicfire: Tools > MCP Permissions).").arg(op));
    }
    // Card THREE-PHYS: keeping the result changes the model.
    if (op == u"physics" && req.value(QStringLiteral("action")).toString().toLower() == u"bake" && tier < 1)
        return failed(QStringLiteral("render_window op=physics action=bake adds objects to the model: Sophicfire gives this MCP client Read Only "
                                     "permission (the user can change it in Sophicfire: Tools > MCP Permissions)."));
    // Card SCENE-GEOM: adding the scene's forms changes the model.
    if (op == u"scene_geometry" && req.value(QStringLiteral("action")).toString().toLower() == u"add" && tier < 1)
        return failed(QStringLiteral("render_window op=scene_geometry action=add adds objects to the model: Sophicfire gives this MCP client Read Only "
                                     "permission (the user can change it in Sophicfire: Tools > MCP Permissions)."));
    // Card THREE-SHOW: changing the presentation is a document change; exporting it writes files.
    if (op == u"show") {
        const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("list")).toLower();
        const bool changes = action == u"add" || action == u"update" || action == u"remove" || action == u"move" || action == u"settings";
        if (changes && tier < 1)
            return failed(QStringLiteral("render_window op=show action=%1 changes the document's presentation: Sophicfire gives this MCP client Read "
                                         "Only permission (the user can change it in Sophicfire: Tools > MCP Permissions).").arg(action));
        if (action != u"export") return std::nullopt;
        if (tier < 2)
            return failed(QStringLiteral("render_window op=show action=export writes files: Sophicfire gives this MCP client %1 permission; it needs "
                                         "Full (the user can change it in Sophicfire: Tools > MCP Permissions).").arg(tierWord(tier)));
        QString why;
        QStringList where;
        if (req.contains(QStringLiteral("path"))) {
            const QString path = outputPath(req, showExportType(req), &why);
            if (path.isEmpty()) return failed(why);
            where << path;
        }
        if (req.contains(QStringLiteral("folder"))) where << req.value(QStringLiteral("folder")).toString();
        if (where.isEmpty()) return std::nullopt;
        const QString said = QStringLiteral("render_window show export %1").arg(where.join(QStringLiteral(", ")));
        m_mcpFileAsk = QStringLiteral("waiting for the user to allow in Sophicfire: %1").arg(said);
        const bool allowed = mcpAsk(qtr("AI wants to export the presentation"),
                                    qtr("An AI client connected through MCP wants to write the render window's presentation (pictures of its stops "
                                        "and/or a video or a PDF) here. Allow it?"),
                                    where.join(u'\n'), said);
        m_mcpFileAsk = allowed ? QStringLiteral("the user allowed: %1").arg(said) : QStringLiteral("not allowed: %1").arg(said);
        if (!allowed) return failed(mcpRefused(QStringLiteral("The user did not allow writing %1.").arg(where.join(QStringLiteral(", ")))));
        return std::nullopt;
    }
    if (op != u"save_image" && op != u"record") return std::nullopt;
    if (tier < 2)
        return failed(QStringLiteral("render_window op=%1 writes a file: Sophicfire gives this MCP client %2 permission; it needs Full (the user can "
                                     "change it in Sophicfire: Tools > MCP Permissions).").arg(op, tierWord(tier)));
    QString why;
    const QString path = outputPath(req, op == u"record" ? QStringLiteral("mp4") : QStringLiteral("png"), &why);
    if (path.isEmpty()) return failed(why);
    const QString said = QStringLiteral("render_window %1 %2").arg(op, path);
    m_mcpFileAsk = QStringLiteral("waiting for the user to allow in Sophicfire: %1").arg(said);
    const bool allowed = mcpAskWrite(op == u"record" ? qtr("AI wants to record a video") : qtr("AI wants to save a picture"),
                                op == u"record" ? qtr("An AI client connected through MCP wants to record the render window's animation into this file. Allow it?")
                                                : qtr("An AI client connected through MCP wants to save a picture of the render window to this file. Allow it?"),
                                path, said);
    if (allowed) m_mcpFileAsk = QStringLiteral("the user allowed: %1").arg(said);
    else if (m_mcpAskTimedOut)
        m_mcpFileAsk = QStringLiteral("nobody answered within %1 s, not allowed (the user must confirm it in Sophicfire): %2").arg(m_mcpAskTimedOut).arg(said);
    else m_mcpFileAsk = QStringLiteral("the user did not allow: %1").arg(said);
    if (!allowed) return failed(mcpRefused(QStringLiteral("The user did not allow writing %1.").arg(path)));
    return std::nullopt;
}

QStringList MainWindow::runScriptRenderRequests(const QJsonArray& requests)
{
    QStringList out;
    for (const auto& v : requests) {
        QJsonObject req = v.toObject();
        const QString op = req.value(QStringLiteral("op")).toString();
        req["cmd"] = QStringLiteral("render_window");
        QJsonObject r;
        if (m_controlViaMcp) {
            if (const std::optional<QJsonObject> refused = mcpRenderWindowGate(req, mcpTier())) r = *refused;
        }
        if (r.isEmpty()) r = mcpRenderWindowRequest(req);
        const QString text = r.value(QStringLiteral("ok")).toBool() ? r.value(QStringLiteral("text")).toString() : r.value(QStringLiteral("error")).toString();
        out << QStringLiteral("render window %1%2: %3").arg(op, r.value(QStringLiteral("ok")).toBool() ? QString() : QStringLiteral(" FAILED"), text.simplified());
        if (!r.value(QStringLiteral("ok")).toBool() && (!RenderWebView::available() || headless())) {
            if (requests.size() > 1) out << QStringLiteral("render window: the other %1 request(s) were not tried").arg(requests.size() - 1);
            break;
        }
    }
    return out;
}

QJsonObject MainWindow::mcpRenderWindowRequest(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("status")).toLower();
    if (!RenderWebView::available()) return failed(RenderWebView::unavailableText());
    // Card UVMAT: op=material with a ready material's name or images only writes on the objects (user text), which an
    // export carries: that works in a program without windows too. Everything else needs the window.
    if (headless() && op != u"material") return failed(QStringLiteral("The render window is not opened in a program run without windows (headless)."));
    auto ok = [](QJsonObject o) {
        o["ok"] = true;
        return o;
    };
    if (op == u"close") {
        const bool was = !m_renderWindow.isNull();
        if (m_renderWindow) m_renderWindow->close();
        return ok({{"text", was ? QStringLiteral("The render window is closed.") : QStringLiteral("The render window was not open.")}});
    }
    if (op == u"get_scene") {
        const QString scene = QString::fromStdString(dn::render::documentScene(m_doc));
        const QString builtin = QString::fromStdString(dn::render::builtinScene(scene.toStdString()));
        QJsonArray own;
        for (const dn::render::OwnScene& s : dn::render::ownScenes(m_doc))
            own.append(QJsonObject{{"number", s.id}, {"from", QString::fromStdString(s.from)}, {"shown", s.shown}});
        return ok({{"name", builtin}, {"code", builtin.isEmpty() ? scene : RenderWindow::builtinSceneCode(builtin)}, {"own_scenes", own},
                   {"open", !m_renderWindow.isNull()}});
    }
    if (op == u"status" && !m_renderWindow) return ok({{"open", false}, {"text", QStringLiteral("The render window is not open (render_window op=open).")}});
    if (op != u"open" && op != u"set_scene" && op != u"status" && op != u"screenshot" && op != u"camera" && op != u"save_image" && op != u"record" &&
        op != u"materials" && op != u"material" && op != u"environment" && op != u"play" && op != u"show" &&
        op != u"physics" && op != u"scene_geometry")
        return failed(QStringLiteral("render_window takes op=open, set_scene, get_scene, materials, material, environment, play, show, physics, scene_geometry, screenshot, "
                                     "camera, save_image, record, status or close; not %1.").arg(op));
    const int width = req.value(QStringLiteral("width")).toInt(0), height = req.value(QStringLiteral("height")).toInt(0);
    // Card THREE-SHOW: the presentation: its stops (named views with a scene, the sun, a layer state, materials, a
    // caption, a time and a transition), kept in the document; played full screen or a stop at a time, exported.
    if (op == u"show") {
        const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("list")).toLower();
        dn::render::Show show = dn::render::documentShow(m_doc);
        auto listed = [&](const QString& head) {
            QJsonArray stops;
            QStringList lines;
            for (size_t i = 0; i < show.stops.size(); ++i) {
                const auto& st = show.stops[i];
                QJsonObject o = QJsonDocument::fromJson(QByteArray::fromStdString(dn::render::stopJson(st))).object();
                o["index"] = int(i + 1);
                const bool there = dn::namedViewIndex(m_doc.namedViews(), st.view) >= 0;
                if (!there) o["missing_view"] = true;
                stops.append(o);
                lines << QStringLiteral("%1. %2%3%4, %5 %6 s then %7 s%8%9%10%11")
                             .arg(i + 1)
                             .arg(QString::fromStdString(st.view))
                             .arg(there ? QString() : QStringLiteral(" (no such named view)"))
                             .arg(st.title.empty() ? QString() : QStringLiteral(" \"%1\"").arg(QString::fromStdString(st.title)))
                             .arg(QString::fromStdString(st.transition))
                             .arg(st.transition == "cut" ? 0.0 : st.glide)
                             .arg(st.hold)
                             .arg(st.scene.empty() ? QString() : QStringLiteral(", scene %1").arg(QString::fromStdString(st.scene)))
                             .arg(st.sun ? QStringLiteral(", sun %1 h").arg(*st.sun) : QString())
                             .arg(st.animate.empty() ? QString() : QStringLiteral(", %1").arg(QString::fromStdString(st.animate)))
                             .arg(st.walk ? QStringLiteral(", walk here") : QString());
                if (const QString note = RenderShowPanel::sunNote(m_doc, st); !note.isEmpty()) {
                    lines.back() += QStringLiteral(". %1").arg(note);
                    o["sun_note"] = note;
                    stops[int(i)] = o;
                }
                if (!st.section.empty()) lines.back() += QStringLiteral(", section \"%1\"").arg(QString::fromStdString(st.section));
            }
            QString text = head;
            if (!text.isEmpty()) text += u'\n';
            text += show.stops.empty() ? QStringLiteral("The presentation has no stops.")
                                       : QStringLiteral("The presentation (%1 stops, %2 s in all, %3%4):\n%5")
                                             .arg(show.stops.size())
                                             .arg(dn::render::showSeconds(show))
                                             .arg(show.autoplay ? QStringLiteral("goes on by itself") : QStringLiteral("goes on with a key or a click"))
                                             .arg(show.loop ? QStringLiteral(", loops") : QString())
                                             .arg(lines.join(u'\n'));
            return ok({{"stops", stops}, {"autoplay", show.autoplay}, {"loop", show.loop}, {"seconds", dn::render::showSeconds(show)}, {"text", text}});
        };
        if (action == u"list") return listed({});
        // the stop's fields given in the request (the same names as in the list)
        QJsonObject fields;
        for (const char* k : {"view", "title", "caption", "hold", "transition", "glide", "scene", "sun", "sun_to", "layer_state", "materials", "animate", "walk", "section"})
            if (req.contains(QLatin1String(k))) fields[QLatin1String(k)] = req.value(QLatin1String(k));
        auto index = [&](const char* key, int fallback) {
            const int i = req.value(QLatin1String(key)).toInt(fallback);
            return i - 1;  // 1-based in requests
        };
        auto store = [&](const QString& undo) {
            m_doc.changeDocumentText(dn::render::kShowKey, dn::render::showJson(show), undo.toStdString());
            setWindowModified(true);
            if (m_renderWindow) m_renderWindow->refreshShowPanel();
        };
        auto checkStop = [&](const dn::render::ShowStop& st) -> QString {
            if (st.view.empty()) return QStringLiteral("A stop needs view= (a named view's name; view=\"current\" saves the render window's camera as one).");
            if (dn::namedViewIndex(m_doc.namedViews(), st.view) < 0) return QStringLiteral("There is no named view %1.").arg(QString::fromStdString(st.view));
            if (!st.scene.empty() && dn::render::builtinScene(st.scene).empty())
                return QStringLiteral("scene is a built-in scene's name (Studio, Daylight, Waterfront, Night) or empty for the document's own.");
            if (!st.layerState.empty() && dn::findLayerState(m_doc, st.layerState) < 0)
                return QStringLiteral("There is no layer state %1.").arg(QString::fromStdString(st.layerState));
            return {};
        };
        if (action == u"add" || action == u"update") {
            if (fields.value(QStringLiteral("view")).toString().compare(QStringLiteral("current"), Qt::CaseInsensitive) == 0) {
                if (!m_renderWindow) return failed(QStringLiteral("view=current takes the render window's camera: open it first (op=open)."));
                QString why;
                const QJsonObject cam = m_renderWindow->cameraNow(&why);
                if (cam.isEmpty()) return failed(why);
                const QString name = addNamedViewFromPage(cam, req.value(QStringLiteral("name")).toString());
                if (name.isEmpty()) return failed(QStringLiteral("The render window's camera could not be kept as a named view."));
                fields["view"] = name;
            }
            dn::render::ShowStop st;
            int at = int(show.stops.size());
            if (action == u"update") {
                at = index("index", 0);
                if (at < 0 || at >= int(show.stops.size()))
                    return failed(QStringLiteral("update takes index= 1 to %1 (the stop's number in the list).").arg(show.stops.size()));
                st = show.stops[size_t(at)];
            } else if (req.contains(QStringLiteral("index"))) {
                at = std::clamp(index("index", 0), 0, int(show.stops.size()));
            }
            std::string why;
            if (!dn::render::applyStopFields(st, QJsonDocument(fields).toJson(QJsonDocument::Compact).toStdString(), &why))
                return failed(QString::fromStdString(why));
            if (const QString bad = checkStop(st); !bad.isEmpty()) return failed(bad);
            if (action == u"add") show.stops.insert(show.stops.begin() + at, st);
            else show.stops[size_t(at)] = st;
            if (req.contains(QStringLiteral("autoplay"))) show.autoplay = req.value(QStringLiteral("autoplay")).toBool();
            if (req.contains(QStringLiteral("loop"))) show.loop = req.value(QStringLiteral("loop")).toBool();
            store(action == u"add" ? QStringLiteral("Presentation: add a stop") : QStringLiteral("Presentation: edit a stop"));
            return listed(action == u"add" ? QStringLiteral("Stop %1 added (one undo step).").arg(at + 1)
                                           : QStringLiteral("Stop %1 changed (one undo step).").arg(at + 1));
        }
        if (action == u"settings") {
            if (req.contains(QStringLiteral("autoplay"))) show.autoplay = req.value(QStringLiteral("autoplay")).toBool();
            if (req.contains(QStringLiteral("loop"))) show.loop = req.value(QStringLiteral("loop")).toBool();
            store(QStringLiteral("Presentation: settings"));
            return listed(QStringLiteral("Presentation settings kept."));
        }
        if (action == u"remove" || action == u"move") {
            const int at = index("index", 0);
            if (at < 0 || at >= int(show.stops.size()))
                return failed(QStringLiteral("%1 takes index= 1 to %2.").arg(action).arg(show.stops.size()));
            if (action == u"remove") {
                show.stops.erase(show.stops.begin() + at);
                store(QStringLiteral("Presentation: remove a stop"));
                return listed(QStringLiteral("Stop %1 removed (its named view stays).").arg(at + 1));
            }
            const int to = std::clamp(index("to", 0), 0, int(show.stops.size()) - 1);
            const dn::render::ShowStop st = show.stops[size_t(at)];
            show.stops.erase(show.stops.begin() + at);
            show.stops.insert(show.stops.begin() + to, st);
            store(QStringLiteral("Presentation: reorder"));
            return listed(QStringLiteral("Stop %1 is now stop %2.").arg(at + 1).arg(to + 1));
        }
        if (action != u"play" && action != u"goto" && action != u"next" && action != u"prev" && action != u"stop" && action != u"state" &&
            action != u"export")
            return failed(QStringLiteral("render_window op=show takes action=list, add, update, remove, move, settings, play, goto, next, prev, "
                                         "state, stop or export; not %1.").arg(action));
        const QScopedValueRollback<bool> answering(m_renderAnswering, true);
        RenderWindow* rw = showRenderWindow();
        if (!rw->waitLoaded(60000)) return failed(QStringLiteral("The render window's page did not load the model within 60 s."));
        QString why;
        auto state = [&](const QString& text) {
            QJsonObject st = rw->showState(&why);
            st["text"] = text;
            return ok(st);
        };
        if (action == u"stop") {
            rw->endShow();
            return ok({{"text", QStringLiteral("The presentation ended; the render window is as it was.")}});
        }
        if (action == u"state") return state(rw->showing() ? QStringLiteral("At stop %1 of %2.").arg(rw->showAt() + 1).arg(show.stops.size())
                                                           : QStringLiteral("No presentation is playing."));
        if (action == u"play") {
            const int from = index("from", req.value(QStringLiteral("index")).toInt(1));
            if (!rw->startShow(from, req.value(QStringLiteral("full_screen")).toBool(true), &why)) return failed(why);
            return state(QStringLiteral("The presentation plays from stop %1 of %2%3. render_window op=show action=next / prev / stop, or the user's "
                                        "keys (→ Space or a click: next, ←: back, Esc: end).")
                             .arg(rw->showAt() + 1).arg(show.stops.size())
                             .arg(req.value(QStringLiteral("full_screen")).toBool(true) ? QStringLiteral(", full screen") : QString()));
        }
        if (action == u"goto" || action == u"next" || action == u"prev") {
            int to = index("index", 1);
            if (action == u"next") to = rw->showing() ? rw->showAt() + 1 : 0;
            if (action == u"prev") to = rw->showing() ? rw->showAt() - 1 : 0;
            if (to < 0 || to >= int(show.stops.size())) return failed(QStringLiteral("There is no stop %1 (1 to %2).").arg(to + 1).arg(show.stops.size()));
            if (!rw->gotoStop(to, &why)) return failed(why);
            // a picture is of the stop once there: wait for the camera
            const double wait = req.value(QStringLiteral("seconds")).toDouble(-1);
            if (wait > 0) {
                QElapsedTimer t;
                t.start();
                while (t.elapsed() < qint64(std::min(wait, 60.0) * 1000)) QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            }
            const QString note = RenderShowPanel::sunNote(m_doc, show.stops[size_t(to)]);
            return state(QStringLiteral("Stop %1 of %2 (%3).").arg(to + 1).arg(show.stops.size()).arg(QString::fromStdString(show.stops[size_t(to)].view)) +
                         (note.isEmpty() ? QString() : QStringLiteral(" ") + note));
        }
        // export: a PNG of each stop into folder=, and/or the whole show as a video into path=
        const QString folder = req.value(QStringLiteral("folder")).toString();
        const bool video = req.contains(QStringLiteral("path"));
        if (folder.isEmpty() && !video) return failed(QStringLiteral("export takes folder= (a PNG of each stop) and/or path= (a .mp4 of the whole show, or a .pdf: its storyboard sheets)."));
        QJsonObject out;
        QStringList said;
        if (!folder.isEmpty()) {
            const QStringList files = rw->showPictures(folder, width, height, &why);
            if (files.isEmpty()) return failed(why);
            out["pictures"] = QJsonArray::fromStringList(files);
            said << QStringLiteral("%1 pictures in %2").arg(files.size()).arg(folder);
        }
        if (video && showExportType(req) == u"pdf") {
            const QString path = outputPath(req, QStringLiteral("pdf"), &why);
            if (path.isEmpty()) return failed(why);
            dn::render::SheetOptions o;
            o.paper = req.value(QStringLiteral("paper")).toString(QStringLiteral("a3")).toLower().toStdString();
            if (!dn::render::validPaper(o.paper)) return failed(QStringLiteral("paper is a4, a3 or 16x9 (lying)."));
            o.perPage = req.value(QStringLiteral("per_page")).toInt(6);
            if (!dn::render::validPerPage(o.perPage)) return failed(QStringLiteral("per_page is 3, 6 or 9."));
            o.sectionPages = req.value(QStringLiteral("section_pages")).toBool(false);
            o.showTransition = req.value(QStringLiteral("show_transitions")).toBool(false);
            o.project = req.value(QStringLiteral("project")).toString(m_path.isEmpty() ? QString() : QFileInfo(m_path).completeBaseName()).toStdString();
            QJsonObject info;
            QString text;
            if (!exportShowSheets(path, o, nullptr, &info, &text, &why)) return failed(why);
            out["sheets"] = info;
            QString line = QStringLiteral("%1 stops on %2 pages of storyboard sheets in %3").arg(info.value(QStringLiteral("stops")).toInt()).arg(info.value(QStringLiteral("pages")).toInt()).arg(path);
            QStringList cut;
            for (const auto& c : info.value(QStringLiteral("text_cut_at_stops")).toArray()) cut << QString::number(c.toInt());
            if (!cut.isEmpty()) line += QStringLiteral(" (the text of stop %1 did not fit and is cut short: shorten it, or per_page=3)").arg(cut.join(QStringLiteral(", ")));
            said << line;
        } else if (video) {
            const QString path = outputPath(req, QStringLiteral("mp4"), &why);
            if (path.isEmpty()) return failed(why);
            QJsonObject info;
            if (!rw->recordShow(path, req.value(QStringLiteral("fps")).toInt(30), width > 0 ? width : 1920, height > 0 ? height : 1080, &why, &info))
                return failed(why);
            out["video"] = info;
            said << QStringLiteral("a %1 s video of %2 stops (%3 frames) in %4, rendered in %5 s")
                        .arg(info.value(QStringLiteral("seconds")).toDouble(), 0, 'f', 1)
                        .arg(info.value(QStringLiteral("stops")).toInt())
                        .arg(info.value(QStringLiteral("frames")).toInt())
                        .arg(path)
                        .arg(info.value(QStringLiteral("render_seconds")).toDouble(), 0, 'f', 1);
        }
        QString text = QStringLiteral("Exported %1.").arg(said.join(QStringLiteral(" and ")));
        for (size_t i = 0; i < show.stops.size(); ++i)
            if (const QString note = RenderShowPanel::sunNote(m_doc, show.stops[i]); !note.isEmpty()) text += QStringLiteral(" Stop %1: %2").arg(i + 1).arg(note);
        out["text"] = text;
        return ok(out);
    }

    // Card THREE-TEX: one of the user's own environment images (path=; "none" or empty takes it away), written into the
    // document's scene code as an sf.environment line.
    if (op == u"environment") {
        QString path = req.value(QStringLiteral("path")).toString().trimmed();
        if (path.compare(QStringLiteral("none"), Qt::CaseInsensitive) == 0) path.clear();
        if (!path.isEmpty() && QFileInfo(path).isRelative() && !documentFolder().isEmpty()) path = QDir(documentFolder()).absoluteFilePath(path);
        if (!path.isEmpty() && !QFileInfo(path).isFile())
            return failed(QStringLiteral("render_window op=environment: there is no file %1 (give the absolute path of an .hdr, .exr, .jpg or .png "
                                         "panorama of the user's own).").arg(path));
        const QString said = setRenderEnvironment(path, req.value(QStringLiteral("intensity")).toDouble(1), req.value(QStringLiteral("rotation")).toDouble(0),
                                                  req.value(QStringLiteral("background")).toBool(false));
        RenderWindow* w = showRenderWindow();
        if (!w->waitLoaded(60000) && !w->pageReady()) return failed(QStringLiteral("The render window's page did not come up."));
        const QJsonObject r = w->reloadScene(20000);
        return ok({{"scene", r},
                   {"text", (said.isEmpty() ? QStringLiteral("The scene already had that environment image.") : said) +
                                QStringLiteral(" Scene: %1.").arg(sceneResultText(r))}});
    }

    // Card THREE-MAT: which objects get the material: ids=[..] or selection="selected" (the viewport's selection).
    std::vector<int> materialIds;
    QString material;
    if (op == u"material") {
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) if (v.toInt() > 0) materialIds.push_back(v.toInt());
        if (materialIds.empty() && req.value(QStringLiteral("selection")).toString(QStringLiteral("selected")).toLower() == u"selected")
            for (const auto id : m_doc.selected()) materialIds.push_back(int(id));
        material = req.value(QStringLiteral("material")).toString().trimmed();
        if (materialIds.empty())
            return failed(QStringLiteral("render_window op=material: no objects (nothing is selected in Sophicfire; give ids=[..] or select some first)."));
        // Card THREE-TEX: the user's own images: texture= (the colour image), normal_map=, roughness_map=, ao_map=
        // (a path; "none" takes it away), tile=[w, h] metres one image covers, tile_rotation= degrees.
        static const std::pair<const char*, const char*> kTex[] = {{"texture", "Map"}, {"normal_map", "NormalMap"},
                                                                   {"roughness_map", "RoughnessMap"}, {"ao_map", "AoMap"}};
        bool texGiven = req.contains(QStringLiteral("tile")) || req.contains(QStringLiteral("tile_rotation"));
        for (const auto& [arg, kind] : kTex) texGiven = texGiven || req.contains(QString::fromLatin1(arg));
        if (texGiven) {
            const dn::matlib::Preset* p = material.isEmpty() ? nullptr : dn::matlib::preset(material.toStdString());
            if (!material.isEmpty() && !p)
                return failed(QStringLiteral("render_window op=material: texture= goes with a ready material's name (material=brick, plaster ...) or "
                                             "alone (plaster under it); for a three.js material give the image in the scene code: "
                                             "sf.material(match, {map: sf.texture(path, {tile: [w, h]})})."));
            std::vector<dn::ObjectId> ids(materialIds.begin(), materialIds.end());
            QStringList said, missing;
            QString why;
            double tw = 0, th = 0;
            const QJsonValue tile = req.value(QStringLiteral("tile"));
            if (tile.isArray()) { tw = tile.toArray().at(0).toDouble(); th = tile.toArray().size() > 1 ? tile.toArray().at(1).toDouble() : tw; }
            else if (tile.isDouble()) tw = th = tile.toDouble();
            else if (tile.isString()) {
                const QStringList parts = tile.toString().split(QRegularExpression(QStringLiteral("[ ,;x]+")), Qt::SkipEmptyParts);
                tw = parts.value(0).toDouble();
                th = parts.size() > 1 ? parts.value(1).toDouble() : tw;
            }
            if (!tile.isUndefined() && (tw <= 0 || th <= 0))
                return failed(QStringLiteral("render_window op=material: tile= is [width, height] in metres, both above 0 (bricks: [0.24, 0.12])."));
            const QString folder = documentFolder();
            materialsEdit(QStringLiteral("Material Texture"), [&](dn::Document& d) {
                if (p) dn::matlib::assign(d, ids, *p);
                for (const auto& [arg, kind] : kTex) {
                    if (!req.contains(QString::fromLatin1(arg))) continue;
                    QString path = req.value(QString::fromLatin1(arg)).toString().trimmed();
                    if (path.compare(QStringLiteral("none"), Qt::CaseInsensitive) == 0) path.clear();
                    if (!path.isEmpty() && QFileInfo(path).isRelative() && !folder.isEmpty()) path = QDir(folder).absoluteFilePath(path);
                    if (!path.isEmpty() && !QFileInfo(path).isFile()) missing << path;
                    dn::matlib::setTexture(d, ids, kind, path.toStdString(), folder.toStdString());
                    said << (path.isEmpty() ? QStringLiteral("material.%1 taken away").arg(QString::fromLatin1(kind))
                                            : QStringLiteral("material.%1=%2").arg(QString::fromLatin1(kind), path));
                }
                if (tw > 0) {
                    dn::matlib::setTile(d, ids, tw, th);
                    said << QStringLiteral("material.TileSize=%1,%2").arg(tw).arg(th);
                }
                if (req.contains(QStringLiteral("tile_rotation"))) {
                    dn::matlib::setTileRotation(d, ids, req.value(QStringLiteral("tile_rotation")).toDouble());
                    said << QStringLiteral("material.TileRotation=%1").arg(req.value(QStringLiteral("tile_rotation")).toDouble());
                }
            });
            setWindowModified(true);
            return ok({{"source", "panel"}, {"missing", QJsonArray::fromStringList(missing)},
                       {"text", QStringLiteral("%1 object(s)%2: %3 (user text, one undo step). One image covers the tile size in metres on walls, "
                                               "floors and curved surfaces alike (no UVs needed); a colour image makes the colour white (the "
                                               "colour then tints it).%4")
                                    .arg(materialIds.size())
                                    .arg(p ? QStringLiteral(" get %1").arg(QString::fromUtf8(p->id)) : QString(), said.join(QStringLiteral(", ")),
                                         missing.isEmpty() ? QString()
                                                           : QStringLiteral(" Not found (the material keeps its colour until the file is there): %1.")
                                                                 .arg(missing.join(QStringLiteral(", "))))}});
        }
        if (material.isEmpty())
            return failed(QStringLiteral("render_window op=material takes material= : a ready material's name ('copper', 'brushed steel', 'frosted glass' ...; "
                                         "op=materials lists them) or a three.js expression (new THREE.MeshPhysicalMaterial({...}))."));
        // Card THREE-MAT2: a ready material's name is written on the objects (user text material.Name and its values,
        // as the Materials panel does: saved in the file, exported, seen by the panel); "automatic" takes it away.
        // A three.js expression still goes into the scene code below.
        std::vector<dn::ObjectId> ids(materialIds.begin(), materialIds.end());
        QStringList shown;
        for (int id : materialIds) {
            const dn::Object* o = m_doc.find(dn::ObjectId(id));
            shown << (o && !o->name.empty() ? QString::fromStdString(o->name) + QStringLiteral(" (%1)").arg(id) : QString::number(id));
        }
        const QString who = shown.mid(0, 20).join(QStringLiteral(", ")) + (shown.size() > 20 ? QStringLiteral(" ...") : QString());
        const QString low = material.toLower();
        if (low == u"automatic" || low == u"auto" || low == u"none") {
            int n = 0;
            materialsEdit(QStringLiteral("Remove Material"), [&](dn::Document& d) { n = dn::matlib::remove(d, ids); });
            setWindowModified(true);
            return ok({{"text", QStringLiteral("%1 object(s) back to the automatic material (their material.* user text taken away, one undo step): %2.")
                                    .arg(n).arg(who)}});
        }
        if (const dn::matlib::Preset* p = dn::matlib::preset(material.toStdString())) {
            int n = 0;
            materialsEdit(QStringLiteral("Material %1").arg(QString::fromUtf8(p->name)), [&](dn::Document& d) { n = dn::matlib::assign(d, ids, *p); });
            setWindowModified(true);
            return ok({{"source", "panel"},
                       {"text", QStringLiteral("%1 object(s) get %2: %3. Written on the objects as user text material.Name=%2 (with its colour, "
                                               "material.Metallic %4, .Roughness %5, .Opacity %6; one undo step), as the Materials panel does: "
                                               "the render window shows it, the panel sees it, glTF / USD export carries it. A scene's own "
                                               "sf.material still wins over it.")
                                    .arg(n).arg(QString::fromUtf8(p->id), who).arg(p->metallic).arg(p->roughness).arg(p->opacity)}});
        }
        if (dn::render::materialLine({1}, material.toStdString()).find("sf.preset(") != std::string::npos) {
            QStringList names;
            for (const auto& q : dn::matlib::presets()) names << QString::fromUtf8(q.id);
            return failed(QStringLiteral("There is no ready material \"%1\"; there are %2. Or give a three.js expression.").arg(material, names.join(QStringLiteral(", "))));
        }
    }
    if (headless())
        return failed(QStringLiteral("The render window is not opened in a program run without windows (headless): there op=material takes a ready "
                                     "material's name (red brick, brushed steel ...), automatic, or images (texture=, tile= ...), which are written "
                                     "on the objects and go along with an export; a three.js expression needs the window."));

    // A scene given with open, or set_scene: the document's scene, one undo step.
    QString code;
    if (op == u"set_scene" || op == u"open") {
        code = req.value(QStringLiteral("code")).toString();
        const QString scene = req.value(QStringLiteral("scene")).toString().trimmed();
        if (!scene.isEmpty()) {
            if (dn::render::builtinScene(scene.toStdString()).empty())
                return failed(QStringLiteral("scene is Studio, Daylight, Waterfront or Night, not %1 (for your own scene give code=).").arg(scene));
            code = scene;
        }
        // One of the document's own scenes, kept while another was shown.
        if (const int number = req.value(QStringLiteral("own_scene")).toInt(); number > 0) {
            QStringList numbers;
            code.clear();
            for (const dn::render::OwnScene& s : dn::render::ownScenes(m_doc)) {
                numbers << QString::number(s.id);
                if (s.id == number) code = QString::fromStdString(s.code);
            }
            if (code.isEmpty())
                return failed(QStringLiteral("The document has no own scene %1 (%2).").arg(number)
                                  .arg(numbers.isEmpty() ? QStringLiteral("it has none") : QStringLiteral("it has ") + numbers.join(QStringLiteral(", "))));
        }
        if (op == u"set_scene" && code.trimmed().isEmpty()) return failed(QStringLiteral("set_scene takes code= (an ES module, default export setup(sf)), scene=Studio|Daylight|Waterfront|Night|Coast|Island|Inland or own_scene= (a number get_scene lists)."));
        if (!code.trimmed().isEmpty()) setRenderScene(code);
    }
    const bool opened = m_renderWindow.isNull();
    // The request that opens the window is answered when its scene has loaded, with what the scene said: not at once as
    // "a window opened" (MainWindow::eventFilter), which left a script's run_code, and op=open itself, without its answer.
    const bool asking = m_mcpAsking;
    m_mcpAsking = true;
    RenderWindow* w = showRenderWindow();
    m_mcpAsking = asking;
    if (!w->waitLoaded(opened ? 300000 : 60000) && !w->pageReady())
        return failed(QStringLiteral("The render window's page did not come up: %1").arg(w->status(2000).value(QStringLiteral("live")).toString()));
    // Card SCENE-GEOM: the forms the scene's code adds that the model does not have: listed, added to the model, or kept
    // in the scene only.
    if (op == u"scene_geometry") {
        QString why;
        const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("list")).toLower();
        if (action == u"add") {
            const QJsonObject r = w->addSceneGeometry(&why);
            if (r.isEmpty()) return failed(why);
            QJsonObject o = r;
            o["text"] = r.value(QStringLiteral("said")).toString();
            return ok(o);
        }
        if (action == u"keep") {
            w->keepSceneGeometry();
            return ok({{"text", QStringLiteral("They stay in the scene only; the window does not ask about them again until the scene changes.")}});
        }
        if (action != u"list") return failed(QStringLiteral("op=scene_geometry takes action=list, add or keep, not %1.").arg(action));
        QJsonObject g = w->sceneGeometry(&why);
        if (g.isEmpty()) return failed(why.isEmpty() ? QStringLiteral("The render window's page did not answer.") : why);
        const QString t = RenderWindow::sceneGeometryText(g);
        g["text"] = t.isEmpty() ? QStringLiteral("The scene code adds nothing the model does not have (only staging: lights, ground, sky ...).") : t;
        return ok(g);
    }
    // Card THREE-PHYS: the model as rigid bodies in the window: start (what stays fixed, the glue), the tools (take away,
    // push, a wrecking ball, a blast, an earthquake, wind), time on, and the result kept in the model.
    if (op == u"physics") {
        QString why;
        const QJsonObject st = w->physics(req, &why);
        if (st.isEmpty()) return failed(why.isEmpty() ? QStringLiteral("The render window's page did not answer.") : why);
        QJsonObject o = st;
        const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("state")).toLower();
        if (!st.value(QStringLiteral("on")).toBool())
            o["text"] = QStringLiteral("Physics is off in the render window.");
        else
            o["text"] = QStringLiteral("Physics %1: %2 bodies (%3 moving, %4 kg), %5 joints holding, %6 broken, %7 moved more than 25 cm, %8 still "
                                       "moving; %9 s of time, %10 ms a step%11.%12")
                            .arg(action)
                            .arg(st.value(QStringLiteral("bodies")).toInt())
                            .arg(st.value(QStringLiteral("dynamic")).toInt())
                            .arg(qint64(st.value(QStringLiteral("mass")).toDouble()))
                            .arg(st.value(QStringLiteral("joints")).toInt())
                            .arg(st.value(QStringLiteral("broken")).toInt())
                            .arg(st.value(QStringLiteral("moved")).toInt())
                            .arg(st.value(QStringLiteral("awake")).toInt())
                            .arg(st.value(QStringLiteral("time")).toDouble())
                            .arg(st.value(QStringLiteral("stepMs")).toDouble())
                            .arg(st.contains(QStringLiteral("buildMs")) && action == u"start"
                                     ? QStringLiteral(", made in %1 ms").arg(st.value(QStringLiteral("buildMs")).toInt()) : QString())
                            .arg(st.contains(QStringLiteral("said")) ? QStringLiteral(" ") + st.value(QStringLiteral("said")).toString() : QString());
        // the command line gets a short line of its own (the numbers stay in the answer)
        if (action == u"start" && st.value(QStringLiteral("on")).toBool()) {
            if (st.value(QStringLiteral("fast")).toBool())
                // card PHYS-FAST: a big model in chunks
                say(QStringLiteral("[AI] ") + qtr("Physics on: %1 objects in %2 chunks, the lowest fixed, %3 glued joins.")
                                                  .arg(st.value(QStringLiteral("objects")).toInt())
                                                  .arg(st.value(QStringLiteral("bodies")).toInt())
                                                  .arg(st.value(QStringLiteral("joints")).toInt()));
            else
                say(QStringLiteral("[AI] ") + qtr("Physics on: %1 objects, %2 glued joins.")
                                                  .arg(st.value(QStringLiteral("bodies")).toInt())
                                                  .arg(st.value(QStringLiteral("joints")).toInt()));
        }
        else if (action == u"bake" && st.contains(QStringLiteral("said")))
            say(QStringLiteral("[AI] ") + st.value(QStringLiteral("said")).toString());
        else if (action == u"stop")
            say(QStringLiteral("[AI] ") + qtr("Physics off."));
        return ok(o);
    }
    // Card THREE-PLAY: the interactive mode: on (the first-person walk, or mode=scene for the scene's own keys and
    // mouse), off, its state, or a walk of `seconds` with keys held (fixed steps: the same every time).
    if (op == u"play") {
        const double s = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
        const double toModel = s > 0 ? 1.0 / s : 1.0;
        auto modelPoint = [&](const QJsonValue& v) {
            const QJsonArray a = v.toArray();
            if (a.size() != 3) return QJsonValue();
            // page metres (x, y up, z towards the viewer) to the model's units (z up)
            return QJsonValue(QJsonArray{a[0].toDouble() * toModel, -a[2].toDouble() * toModel, a[1].toDouble() * toModel});
        };
        auto said = [&](QJsonObject st, const QString& head) {
            QJsonObject m;
            m["on"] = st.value(QStringLiteral("on"));
            m["mode"] = st.value(QStringLiteral("mode"));
            if (st.value(QStringLiteral("eye")).isArray()) {
                m["eye"] = modelPoint(st.value(QStringLiteral("eye")));
                m["feet"] = modelPoint(st.value(QStringLiteral("feet")));
                m["on_floor"] = st.value(QStringLiteral("onFloor"));
                m["heading"] = std::fmod(st.value(QStringLiteral("yaw")).toDouble() + 90 + 3600, 360.0);  // degrees from +x, 90: +y
                m["collision_triangles"] = st.value(QStringLiteral("triangles"));
                m["octree_ms"] = st.value(QStringLiteral("octreeMs"));
            }
            if (st.value(QStringLiteral("before")).isArray()) {
                const QJsonArray b = st.value(QStringLiteral("before")).toArray(), f = st.value(QStringLiteral("feet")).toArray();
                double d = 0;
                for (int i = 0; i < 3 && i < b.size() && i < f.size(); ++i) d += std::pow(f[i].toDouble() - b[i].toDouble(), 2);
                m["moved"] = std::sqrt(d) * toModel;
                m["feet_before"] = modelPoint(st.value(QStringLiteral("before")));
            }
            m["elapsed"] = st.value(QStringLiteral("elapsed"));
            QString text = head;
            if (m.contains(QStringLiteral("eye"))) {
                const QJsonArray e = m.value(QStringLiteral("eye")).toArray();
                text += QStringLiteral(" Eyes at %1, %2, %3 (%4), heading %5 degrees; %6 triangles to collide with (put in a grid in %7 ms).")
                            .arg(e[0].toDouble(), 0, 'f', 0).arg(e[1].toDouble(), 0, 'f', 0).arg(e[2].toDouble(), 0, 'f', 0)
                            .arg(m.value(QStringLiteral("on_floor")).toBool() ? QStringLiteral("standing") : QStringLiteral("in the air"))
                            .arg(m.value(QStringLiteral("heading")).toDouble())
                            .arg(m.value(QStringLiteral("collision_triangles")).toInt()).arg(m.value(QStringLiteral("octree_ms")).toInt());
            }
            if (m.contains(QStringLiteral("moved"))) text += QStringLiteral(" Moved %1.").arg(m.value(QStringLiteral("moved")).toDouble(), 0, 'f', 0);
            m["text"] = text.trimmed();
            m["ok"] = true;
            return m;
        };
        QString why;
        const QJsonValue on = req.value(QStringLiteral("on"));
        if (on.isBool() && !on.toBool()) {
            const QJsonObject st = w->stopPlay(&why);
            if (st.isEmpty()) return failed(why);
            return said(st, QStringLiteral("The interactive mode is off; the window's mouse turns the view again."));
        }
        const QStringList keys = req.value(QStringLiteral("keys")).toVariant().toStringList();
        const double seconds = req.value(QStringLiteral("seconds")).toDouble(0);
        QJsonObject st = w->playState(&why);
        const bool wantStart = on.isBool() || req.contains(QStringLiteral("at")) || req.contains(QStringLiteral("view")) || req.contains(QStringLiteral("mode")) ||
                               !st.value(QStringLiteral("on")).toBool();
        if (wantStart && (seconds <= 0 || !st.value(QStringLiteral("on")).toBool())) {
            QJsonObject o{{"mode", req.value(QStringLiteral("mode")).toString(QStringLiteral("walk"))}};
            if (req.contains(QStringLiteral("at"))) {
                const QJsonArray a = req.value(QStringLiteral("at")).toArray();
                if (a.size() < 2) return failed(QStringLiteral("render_window op=play at= is a point [x, y, z] (the eyes; dropped onto the floor below)."));
                const auto pg = dn::render::pointToPage(ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a.size() > 2 ? a[2].toDouble() : 0), s);
                o["at"] = QJsonArray{pg[0], pg[1], pg[2]};
            }
            if (req.contains(QStringLiteral("heading"))) o["yaw"] = req.value(QStringLiteral("heading")).toDouble() - 90;  // 0: +x, 90: +y (north)
            if (req.contains(QStringLiteral("view"))) {
                bool found = false;
                for (const dn::NamedView& nv : m_doc.namedViews()) found |= QString::fromStdString(nv.name).compare(req.value(QStringLiteral("view")).toString(), Qt::CaseInsensitive) == 0;
                if (!found) return failed(QStringLiteral("There is no named view %1.").arg(req.value(QStringLiteral("view")).toString()));
                o["view"] = req.value(QStringLiteral("view"));
            }
            st = w->startPlay(o, &why);
            if (st.isEmpty()) return failed(why);
            if (seconds <= 0)
                return said(st, st.value(QStringLiteral("mode")).toString() == u"walk"
                                    ? QStringLiteral("Walking (first person; the user: W A S D, mouse, Space, Shift; Esc leaves).")
                                    : QStringLiteral("The scene has the keyboard and the mouse (Esc leaves)."));
        }
        if (seconds > 0) {
            if (st.value(QStringLiteral("mode")).toString() != u"walk") return failed(QStringLiteral("seconds= walks: start with render_window op=play (mode walk) first."));
            QStringList k;
            for (const QString& x : keys) {
                const QString l = x.trimmed().toLower();
                if (l != u"forward" && l != u"back" && l != u"left" && l != u"right" && l != u"run" && l != u"jump")
                    return failed(QStringLiteral("keys are forward, back, left, right, run and jump, not %1.").arg(x));
                k << l;
            }
            const QJsonObject r = w->walkFor(seconds, k, req.value(QStringLiteral("turn")).toDouble(0), &why);
            if (r.isEmpty() || r.contains(QStringLiteral("error"))) return failed(r.isEmpty() ? why : r.value(QStringLiteral("error")).toString());
            return said(r, QStringLiteral("Walked %1 s holding %2.").arg(seconds).arg(k.isEmpty() ? QStringLiteral("nothing") : k.join(QStringLiteral(" + "))));
        }
        return said(st, st.value(QStringLiteral("on")).toBool() ? QStringLiteral("The interactive mode is on (%1).").arg(st.value(QStringLiteral("mode")).toString())
                                                                 : QStringLiteral("The interactive mode is off."));
    }
    QJsonObject out;
    if (op == u"open" || op == u"set_scene") {
        const QJsonObject r = w->reloadScene(20000);
        QEventLoop wait;
        QTimer::singleShot(1200, &wait, &QEventLoop::quit);  // a second of frames, for the frame rate
        wait.exec();
        const QJsonObject s = w->status(3000);
        out = {{"scene", r}, {"status", s},
               {"text", QStringLiteral("%1. Scene %2: %3. %4, %5 objects, %6 triangles.")
                            .arg(op == u"open" ? (opened ? QStringLiteral("The render window is open") : QStringLiteral("The render window was open already"))
                                               : QStringLiteral("The scene is set (one undo step)"),
                                 w->sceneName().isEmpty() ? QStringLiteral("(the document's code)") : w->sceneName(), sceneResultText(r))
                            .arg(s.value(QStringLiteral("hidden")).toBool()
                                     ? QStringLiteral("Frames paused: the window is off screen (pictures and videos still work)")
                                     : QStringLiteral("%1 fps").arg(s.value(QStringLiteral("fps")).toDouble(), 0, 'f', 0))
                            .arg(s.value(QStringLiteral("objects")).toInt())
                            .arg(qint64(s.value(QStringLiteral("triangles")).toDouble()))}};
        // Card SCENE-GEOM: forms the scene adds that the model lacks: AI asks the user about them.
        const QString geom = RenderWindow::sceneGeometryText(s.value(QStringLiteral("sceneGeometry")).toObject());
        if (!geom.isEmpty()) out["text"] = out.value(QStringLiteral("text")).toString() + QLatin1Char(' ') + geom;
        // 2026-12-24 (docs/commands/feedback_0_4_0.md): materials the automatic choice only guessed (from what a part
        // is, not from a material's name), said here so they are checked before a picture, not found wrong after it.
        if (const QJsonArray guessed = w->materials(5000).value(QStringLiteral("guessed")).toArray(); !guessed.isEmpty()) {
            int n = 0;
            QStringList kinds;
            for (const auto& v : guessed) {
                n += v.toObject().value(QStringLiteral("objects")).toInt();
                if (kinds.size() < 4) kinds << QStringLiteral("%1 as %2").arg(v.toObject().value(QStringLiteral("objects")).toInt()).arg(v.toObject().value(QStringLiteral("material")).toString());
            }
            out["text"] = out.value(QStringLiteral("text")).toString() +
                          QStringLiteral(" Materials: %1 object(s) have theirs by a guess from what they are, not from a material's name (%2%3): "
                                         "render_window op=materials lists them under 'Guessed'; check them before a final picture and set what "
                                         "is wrong with op=material.")
                              .arg(n)
                              .arg(kinds.join(QStringLiteral(", ")), guessed.size() > 4 ? QStringLiteral(", ...") : QString());
        }
        return ok(out);
    }
    if (op == u"status") {
        // Card THREE-TEX: the images the materials name that are not there, with those the page could not read.
        QJsonObject st = w->status(3000);
        QStringList missing;
        for (const auto& v : st.value(QStringLiteral("missingImages")).toArray()) missing << v.toString();
        for (const auto& m : dn::matlib::missingTextures(m_doc, documentFolder().toStdString()))
            if (!missing.contains(QString::fromStdString(m))) missing << QString::fromStdString(m);
        st.insert(QStringLiteral("missingImages"), QJsonArray::fromStringList(missing));
        QJsonObject out{{"open", true}, {"status", st}};
        const QString geom = RenderWindow::sceneGeometryText(st.value(QStringLiteral("sceneGeometry")).toObject());
        if (!geom.isEmpty()) out["text"] = geom;   // card SCENE-GEOM
        return ok(out);
    }
    if (op == u"materials") {
        QJsonObject m = w->materials(10000);
        if (m.isEmpty()) return failed(QStringLiteral("The render window's page did not answer."));
        // Card THREE-TEX: images the objects' materials name that are not there (the material keeps its colour).
        QStringList missing;
        for (const auto& x : dn::matlib::missingTextures(m_doc, documentFolder().toStdString())) missing << QString::fromStdString(x);
        m.insert(QStringLiteral("missingTextures"), QJsonArray::fromStringList(missing));
        return ok({{"materials", m}, {"scene", w->sceneName()}});
    }
    if (op == u"material") {
        const QJsonObject before = w->materials(10000);
        const std::string line = dn::render::materialLine(materialIds, material.toStdString());
        if (line.find("sf.preset(") != std::string::npos) {
            QStringList names;
            for (const auto& v : before.value(QStringLiteral("presets")).toArray()) names << v.toString();
            if (!names.isEmpty() && !names.contains(material.toLower()))
                return failed(QStringLiteral("There is no ready material \"%1\"; there are %2. Or give a three.js expression.").arg(material, names.join(QStringLiteral(", "))));
        }
        const QString scene = QString::fromStdString(dn::render::documentScene(m_doc));
        const QString builtin = QString::fromStdString(dn::render::builtinScene(scene.toStdString()));
        const QString base = builtin.isEmpty() ? scene : RenderWindow::builtinSceneCode(builtin);
        const QString code = QString::fromStdString(dn::render::addMaterialLine(base.toStdString(), line));
        QStringList names;
        for (int id : materialIds) {
            const dn::Object* o = m_doc.find(dn::ObjectId(id));
            names << (o && !o->name.empty() ? QString::fromStdString(o->name) + QStringLiteral(" (%1)").arg(id) : QString::number(id));
        }
        dn::render::changeScene(m_doc, code.toStdString(), "Render material", builtin.toStdString());
        setWindowModified(true);
        const QJsonObject r = w->reloadScene(20000);
        const bool good = r.value(QStringLiteral("ok")).toBool();
        return ok({{"scene", r},
                   {"line", QString::fromStdString(line).trimmed()},
                   {"text", QStringLiteral("%1 object(s) get %2: %3. Written into the document's scene code (one undo step) as\n%4\n%5")
                                .arg(materialIds.size())
                                .arg(material, names.mid(0, 20).join(QStringLiteral(", ")) + (names.size() > 20 ? QStringLiteral(" ...") : QString()),
                                     QString::fromStdString(line).trimmed(),
                                     good ? QStringLiteral("The scene runs with it: no errors (render_window op=screenshot to look).")
                                          : QStringLiteral("The scene has an error now: %1 (line %2); undo, or fix it with set_scene.")
                                                .arg(r.value(QStringLiteral("error")).toObject().value(QStringLiteral("text")).toString())
                                                .arg(r.value(QStringLiteral("error")).toObject().value(QStringLiteral("line")).toInt()))}});
    }
    if (op == u"camera") {
        if (req.contains(QStringLiteral("view"))) {
            QString why;
            if (!w->showView(req.value(QStringLiteral("view")).toString(), &why)) return failed(why);
            return ok({{"text", QStringLiteral("The render window shows the named view %1; it no longer follows the viewport.").arg(req.value(QStringLiteral("view")).toString())}});
        }
        if (req.contains(QStringLiteral("follow"))) w->setFollow(req.value(QStringLiteral("follow")).toBool());
        return ok({{"text", w->follow() ? QStringLiteral("The render window's camera follows the active viewport.")
                                        : QStringLiteral("The render window's camera stays where it is (it does not follow the viewport).")}});
    }
    if (op == u"screenshot" || op == u"save_image") {
        QString why;
        const QImage img = w->picture(width, height, &why);
        if (img.isNull()) return failed(why);
        if (op == u"save_image") {
            const QString path = outputPath(req, QStringLiteral("png"), &why);
            if (path.isEmpty()) return failed(why);
            if (!img.save(path, "PNG")) return failed(QStringLiteral("Cannot write %1.").arg(path));
            return ok({{"text", QStringLiteral("Saved a %1 x %2 picture to %3 (%4 bytes).").arg(img.width()).arg(img.height()).arg(path).arg(QFileInfo(path).size())},
                       {"path", path}, {"width", img.width()}, {"height", img.height()}});
        }
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        // 2026-12-24 (the user: when the render window does not look good, tell the AI to rework it with three.js): the
        // picture comes with what to do when it is not good enough, said where the AI looks at it.
        const QString rework =
            w->sceneName().isEmpty()
                ? QStringLiteral(" Not good enough yet? The look is the scene's three.js code: change it (op=get_scene gives it, op=set_scene "
                                 "code= takes it) and look again; get_guide topic=render_window says what to change for what.")
                : QStringLiteral(" This is the ready-made scene as it comes. If the picture is not good enough (flat or dark light, no mood, "
                                 "dull or wrong materials, a bare background), rework it in three.js: op=get_scene gives this scene's code, "
                                 "change the lights, exposure, sky, materials or post-processing and send it with op=set_scene code=, then "
                                 "look again; get_guide topic=render_window says what to change for what.");
        return ok({{"png", QString::fromLatin1(png.toBase64())}, {"size", QJsonArray{img.width(), img.height()}},
                   {"text", QStringLiteral("The render window, %1 x %2, scene %3.").arg(img.width()).arg(img.height())
                                    .arg(w->sceneName().isEmpty() ? QStringLiteral("(the document's code)") : w->sceneName()) + rework}});
    }
    // record
    QString why;
    const QString path = outputPath(req, QStringLiteral("mp4"), &why);
    if (path.isEmpty()) return failed(why);
    QJsonObject info;
    if (!w->record(path, req.value(QStringLiteral("seconds")).toDouble(0), req.value(QStringLiteral("fps")).toInt(30), width > 0 ? width : 1920,
                   height > 0 ? height : 1080, &why, &info))
        return failed(why);
    info["text"] = QStringLiteral("Recorded %1 frames (%2 s at %3 fps, %4 x %5) to %6, %7 bytes, in %8 s.")
                       .arg(info.value(QStringLiteral("frames")).toInt())
                       .arg(info.value(QStringLiteral("seconds")).toDouble(), 0, 'f', 2)
                       .arg(info.value(QStringLiteral("fps")).toInt())
                       .arg(info.value(QStringLiteral("width")).toInt())
                       .arg(info.value(QStringLiteral("height")).toInt())
                       .arg(path)
                       .arg(qint64(info.value(QStringLiteral("bytes")).toDouble()))
                       .arg(info.value(QStringLiteral("render_seconds")).toDouble(), 0, 'f', 1);
    return ok(info);
}

QString MainWindow::addNamedViewFromPage(const QJsonObject& cam, const QString& wanted)
{
    const QJsonArray e = cam.value(QStringLiteral("eye")).toArray(), t = cam.value(QStringLiteral("target")).toArray();
    if (e.size() != 3 || t.size() != 3) return {};
    const double s = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
    const double k = s > 0 ? 1.0 / s : 1.0;
    // page metres (Y up, Z towards the viewer) to the model's units (Z up)
    auto model = [&](const QJsonArray& a) { return ON_3dPoint(a[0].toDouble() * k, -a[2].toDouble() * k, a[1].toDouble() * k); };
    const ON_3dPoint eye = model(e), target = model(t);
    ON_3dVector dir = target - eye;
    if (!dir.Unitize()) return {};
    ViewportWidget* vp = activeViewport();
    ON_3dmView view = vp ? vp->namedView() : ON_3dmView();
    ON_Viewport& v = view.m_vp;
    double l = 0, r = 0, b = 0, tp = 0, n = 0, f = 0;
    v.GetFrustum(&l, &r, &b, &tp, &n, &f);
    const double aspect = (tp - b) > 0 ? (r - l) / (tp - b) : 1.5;
    ON_3dVector up = ON_3dVector::ZAxis - (ON_3dVector::ZAxis * dir) * dir;
    if (!up.Unitize()) up = ON_3dVector::YAxis;
    const bool parallel = cam.value(QStringLiteral("parallel")).toBool();
    v.SetProjection(parallel ? ON::parallel_view : ON::perspective_view);
    v.SetCameraLocation(eye);
    v.SetCameraDirection(dir);
    v.SetCameraUp(up);
    const double dist = eye.DistanceTo(target);
    if (parallel) {
        const double hh = std::max(cam.value(QStringLiteral("height")).toDouble(10) * k, 1e-6) / 2;
        v.SetFrustum(-hh * aspect, hh * aspect, -hh, hh, std::max(dist * 1e-3, 1e-3), std::max(dist * 100, 1.0));
    } else {
        // the page's vertical angle: near * tan(fov / 2) is half the frustum's height
        const double fov = std::clamp(cam.value(QStringLiteral("fov")).toDouble(40), 1.0, 170.0) * ON_PI / 180;
        const double nn = std::max(dist * 1e-3, 1e-3);
        const double hh = nn * std::tan(fov / 2);
        v.SetFrustum(-hh * aspect, hh * aspect, -hh, hh, nn, std::max(dist * 100, 1.0));
    }
    view.SetTargetPoint(target);
    dn::NamedView nv;
    nv.view = view;
    nv.name = wanted.trimmed().isEmpty() ? dn::nextNamedViewName(m_doc.namedViews()) : wanted.trimmed().toStdString();
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo("NamedView");
    m_doc.setNamedViews(dn::withNamedView(m_doc.namedViews(), nv));
    if (own) m_doc.endUndo();
    setWindowModified(true);
    say(qtr("Named view %1 saved from the render window's camera.").arg(QString::fromStdString(nv.name)));
    return QString::fromStdString(nv.name);
}

// Card THREE-PHYS: each moved object (id, page matrix) copied where the physics left it, on a layer of its own; one undo
// step. The answer is a line for the user.
QString MainWindow::bakeRenderPhysics(const QJsonArray& moved, const QString& layer, bool hideOriginals, QString* why)
{
    const double s = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
    std::vector<std::pair<dn::ObjectId, ON_Xform>> list;
    for (const QJsonValue& v : moved) {
        const QJsonObject o = v.toObject();
        const QJsonArray m = o.value(QStringLiteral("matrix")).toArray();
        if (m.size() != 16) continue;
        std::array<double, 16> a{};
        for (int i = 0; i < 16; ++i) a[size_t(i)] = m[i].toDouble();
        list.emplace_back(dn::ObjectId(o.value(QStringLiteral("id")).toDouble()), dn::render::pageMatrixToModel(a, s));
    }
    if (list.empty()) {
        if (why) *why = QStringLiteral("Nothing has moved yet.");
        return {};
    }
    std::string w;
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo("Physics Result");
    const dn::render::PhysicsBake b = dn::render::bakePhysics(m_doc, list, layer.toStdString(), hideOriginals, &w);
    if (own) m_doc.endUndo();
    if (b.made.empty()) {
        if (why) *why = QString::fromStdString(w);
        return {};
    }
    setWindowModified(true);
    return qtr("Physics result kept: %1 objects where they are now, on layer %2%3 (undo takes it back).")
        .arg(b.made.size())
        .arg(QString::fromStdString(b.layerName))
        .arg(b.hidden.empty() ? QString() : qtr(", the originals hidden"));
}

// Card ENV: one group moved or turned with the render window's Building tool: the model's own objects, one undo step.
QJsonArray MainWindow::moveRenderObjects(const QJsonArray& ids, const QJsonArray& matrix, const QString& name, QString* why)
{
    if (m_runner.active()) {
        *why = qtr("Finish the command running in Sophicfire first, then move the building.");
        return {};
    }
    std::array<double, 16> a{};
    bool good = matrix.size() == 16;
    for (int i = 0; good && i < 16; ++i) {
        a[size_t(i)] = matrix[i].toDouble(std::nan(""));
        good = std::isfinite(a[size_t(i)]);
    }
    if (!good) {
        *why = QStringLiteral("not a move");
        return {};
    }
    std::vector<dn::ObjectId> list;
    for (const QJsonValue& v : ids) list.push_back(dn::ObjectId(v.toDouble()));
    const ON_Xform xf = dn::render::pageMatrixToModel(a, ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters));
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo("Move Building");
    const std::vector<dn::ObjectId> moved = dn::render::moveObjects(m_doc, list, xf);
    if (own) m_doc.endUndo();
    QJsonArray out;
    for (dn::ObjectId id : moved) out.append(qint64(id));
    if (moved.empty()) {
        *why = qtr("Nothing moved: the objects are locked or hidden.");
        return out;
    }
    if (moved.size() < list.size()) *why = qtr("%1 objects are locked and stayed where they are.").arg(list.size() - moved.size());
    setWindowModified(true);
    say(qtr("Render window: %1 moved, %2 objects (undo takes it back).").arg(name.isEmpty() ? qtr("the group") : name).arg(moved.size()));
    return out;
}

// Card SCENE-GEOM: the scene's forms (page meshes, metres, Y up) added to the model as mesh objects on layer Render
// Scene; one undo step. The answer is a line for the user.
QString MainWindow::addRenderSceneForms(const QJsonArray& forms, const QString& tag, QString* why)
{
    const double s = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
    std::vector<dn::render::SceneForm> list;
    for (const QJsonValue& v : forms) {
        const QJsonObject o = v.toObject();
        dn::render::SceneForm f;
        f.key = o.value(QStringLiteral("key")).toString().toStdString();
        f.name = o.value(QStringLiteral("name")).toString().toStdString();
        f.material = o.value(QStringLiteral("material")).toString().toStdString();
        const QJsonArray c = o.value(QStringLiteral("colour")).toArray();
        if (c.size() == 3) f.colour = ON_Color(c[0].toInt(), c[1].toInt(), c[2].toInt());
        for (const QJsonValue& x : o.value(QStringLiteral("p")).toArray()) f.positions.push_back(x.toDouble());
        for (const QJsonValue& x : o.value(QStringLiteral("i")).toArray()) f.triangles.push_back(x.toInt());
        list.push_back(std::move(f));
    }
    std::string w;
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo("Add Scene Objects");
    const dn::render::SceneFormsAdded r = dn::render::addSceneForms(m_doc, list, s, tag.toStdString(), "Render Scene", &w);
    if (own) m_doc.endUndo();
    if (r.made.empty()) {
        if (why) *why = QString::fromStdString(w);
        return {};
    }
    setWindowModified(true);
    return qtr("Render window: %1 objects from the scene added to the model on layer Render Scene (undo takes them back).").arg(r.made.size());
}
