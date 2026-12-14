// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39X2 (docs/commands/batch39_plan.md, "39X2 建模思路面板"): the modeling-strategy storyboard in the app. The board
// is kept as the document text dn::board::kStoryboardKey; the window (StrategyBoard) shows and edits it; MCP's storyboard
// tool (McpStoryboard.cpp on the bridge's side) reads and writes it through cmd "storyboard":
//   op=get                       the board (results only flagged), Read Only
//   op=write board={...}         the AI's draft or completion, merged so a user's frames keep their meaning; opens the window
//   op=set_state state=...       building, done (the AI says so), Modeling
//   op=frame_done frame=N        the model's shot after frame N, from the board's camera (the first one sets it)
// and, for tests through the control socket only (not offered through MCP), cmd "storyboard_ui": the user's actions as
// the window does them (move a point, change a frame, draw a line, confirm, hand over, run to a frame).
#include "MainWindow.h"

#include "FloatAboveMain.h"

#include <algorithm>
#include <cmath>

#include <QBuffer>
#include <QColor>
#include <QJsonArray>
#include <QJsonDocument>
#include <QApplication>
#include <QMenu>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QTimer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLocalSocket>
#include <QStandardPaths>

#include "ControlServer.h"
#include "Language.h"
#include "StrategyBoard.h"
#include "ViewportWidget.h"
#include "core/Document.h"
#include "core/NamedItems.h"
#include "core/Storyboard.h"
#include "core/Provenance.h"  // card PROV

namespace {

dn::json::Value toCore(const QJsonValue& v)
{
    const QByteArray text = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    auto parsed = dn::json::parse(text.toStdString());
    return parsed && !parsed->items.empty() ? parsed->items.front() : dn::json::Value();
}

QJsonValue fromCore(const dn::json::Value& v)
{
    dn::json::Value wrap = dn::json::Value::array();
    wrap.push(v);
    return QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(wrap))).array().at(0);
}

QJsonObject sbFail(const QString& why) { return {{"ok", false}, {"error", why}}; }

}  // namespace

dn::board::Board MainWindow::storyboard() const
{
    bool found = false;
    const std::string text = dn::documentTextValue(m_doc, dn::board::kStoryboardKey, &found);
    if (!found || text.empty()) return {};
    const auto v = dn::json::parse(text);
    if (!v) return {};
    auto b = dn::board::readBoard(*v, nullptr);
    return b ? *b : dn::board::Board{};
}

void MainWindow::keepStoryboard(const dn::board::Board& b, const std::string& step)
{
    m_storyboardText = dn::json::write(dn::board::boardJson(b));
    // Card 39X3: a change the user or the AI made is an undo step of the document (named "Storyboard: ..."), so Ctrl+Z takes
    // it back in time order with the model's steps; inside an open step (a command running) it joins that step.
    if (m_loading || step.empty()) dn::setDocumentText(m_doc, dn::board::kStoryboardKey, m_storyboardText);
    else m_doc.changeDocumentText(dn::board::kStoryboardKey, m_storyboardText, step);
    storyboardAutosave(b);
    if (!m_loading) setWindowModified(true);
}

// The user, 2026-11-25 ("这个strategy能保存再打开吗？像这种我要重开的情况，不能每次都重画一遍吧"): besides the copy kept
// in the model's file, the last storyboard is kept in the settings folder, so a restart without saving the model can
// continue it; and a storyboard is saved to / opened from a .sfboard file of its own.
QString MainWindow::storyboardLastPath() const
{
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    const QString base = !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(base).filePath(QStringLiteral("storyboards/last.sfboard"));
}

void MainWindow::storyboardAutosave(const dn::board::Board& b)
{
    if (b.frames.empty() && b.lines.empty()) return;  // an empty board never replaces the last one
    const QString path = storyboardLastPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QByteArray::fromStdString(dn::provenance::stampJson(dn::json::write(dn::board::boardJson(b)))));
}

static std::optional<dn::board::Board> readBoardFile(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return std::nullopt;
    const auto v = dn::json::parse(f.readAll().toStdString());
    if (!v) return std::nullopt;
    return dn::board::readBoard(*v, nullptr);
}

bool MainWindow::storyboardOpenFile(const QString& path)
{
    auto b = readBoardFile(path);
    if (!b) return false;
    if (b->state == "building" || b->state == "confirmed" || b->state == "run_to" || b->state == "handed_over")
        b->state = b->frames.empty() ? "empty" : "draft";  // reopened: it waits for the user again
    b->rewoundTo = dn::board::Board::kNotRewound;
    const std::string step = qtr("Storyboard: opened %1", QFileInfo(path).fileName()).toStdString();
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo(step);
    m_doc.setFrameCheckpoints({});  // another storyboard: the model states kept for this one's frames do not apply
    keepStoryboard(*b, step);
    if (own) m_doc.endUndo();
    if (m_storyboard) m_storyboard->setBoard(*b);
    say(qtr("Storyboard opened: %1 (%2 frames).", QFileInfo(path).fileName(), QString::number(b->frames.size())));
    return true;
}

int MainWindow::storyboardAiConnection() const
{
    int best = 0;
    if (m_control)
        for (QLocalSocket* s : m_control->findChildren<QLocalSocket*>())
            if (s->property("dnMcp").toBool() && s->state() == QLocalSocket::ConnectedState)
                best = std::max(best, s->property("dnBridgeTools").toInt() >= 39 ? 2 : 1);
    return best;
}

void MainWindow::setupStoryboard(QMenu* viewMenu)
{
    QAction* a = viewMenu->addAction(qtr("Modeling Strategy…"), this, [this] { showStoryboard(); });
    a->setToolTip(qtr("The modeling strategy as a storyboard: the steps, drawn on the reference image"));
}

void MainWindow::showStoryboard()
{
    ensureStoryboard();
    m_storyboard->show();
    m_storyboard->raise();
}

// Shown after the request that asked for it has been answered (a window opening during a request answers it as "opened").
void MainWindow::showStoryboardLater()
{
    ensureStoryboard();
    QTimer::singleShot(0, this, [this] {
        if (m_storyboard && !m_storyboard->isVisible()) {
            m_storyboard->show();
            m_storyboard->raise();
        }
    });
}

void MainWindow::ensureStoryboard()
{
    if (!m_storyboard) {
        m_storyboard = new StrategyBoard(this);
        m_storyboard->setWindowFlag(Qt::Window, true);
        m_storyboard->setAttribute(Qt::WA_DeleteOnClose, false);
        m_storyboard->changed = [this](const std::string& what) {
            keepStoryboard(m_storyboard->board(), qtr("Storyboard: %1", QString::fromStdString(what)).toStdString());
            say(qtr("Storyboard: %1", QString::fromStdString(what)));
        };
        m_storyboard->aiListening = [this] { return m_storyboardWaitSeen.isValid() && m_storyboardWaitSeen.elapsed() < 3000; };
        m_storyboard->aiConnection = [this] { return storyboardAiConnection(); };
        m_storyboard->lastInfo = [this] {
            const QString path = storyboardLastPath();
            auto b = readBoardFile(path);
            if (!b || b->frames.empty()) return QString();
            return qtr("%1 frames · %2", QString::number(b->frames.size()),
                       QLocale().toString(QFileInfo(path).lastModified(), QLocale::ShortFormat));
        };
        m_storyboard->openLast = [this] { storyboardOpenFile(storyboardLastPath()); };
        m_storyboard->openFile = [this] {
            const QString path = QFileDialog::getOpenFileName(m_storyboard, qtr("Open Storyboard"), QString(), qtr("Storyboards (*.sfboard)"));
            if (!path.isEmpty() && !storyboardOpenFile(path)) say(qtr("Not a storyboard: %1", path));
        };
        m_storyboard->saveFile = [this] {
            QString path = QFileDialog::getSaveFileName(m_storyboard, qtr("Save Storyboard"), QStringLiteral("storyboard.sfboard"), qtr("Storyboards (*.sfboard)"));
            if (path.isEmpty()) return;
            if (!path.endsWith(QStringLiteral(".sfboard"))) path += QStringLiteral(".sfboard");
            QFile f(path);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                f.write(QByteArray::fromStdString(dn::provenance::stampJson(dn::json::write(dn::board::boardJson(m_storyboard->board())))));  // card PROV: the writer stamp
                say(qtr("Storyboard saved: %1", path));
            }
        };
        m_storyboard->undoAsked = [this](bool redo) { runAction(redo ? QStringLiteral("edit.redo") : QStringLiteral("edit.undo")); };
        m_storyboard->asked = [this](const std::string& action, int frame) {
            dn::board::Board b = m_storyboard->board();
            const std::string step = (action == "confirm"  ? qtr("Storyboard: confirmed")
                                      : action == "run_to" ? qtr("Storyboard: build up to frame %1", QString::number(frame + 1))
                                                           : qtr("Storyboard: handed to the AI"))
                                         .toStdString();
            // Card 39X3: before frames are built again, the model goes back to the state after the last frame that stays
            // (kept when it was built), in the same undo step as the ask. Nothing built yet: the model as it is now is the
            // state before the first frame.
            const bool own = !m_doc.recording() && !m_runner.active();
            bool rewound = false;
            if (own) m_doc.beginUndo(step);
            if (action == "confirm" || action == "run_to") {
                if (std::none_of(b.frames.begin(), b.frames.end(), [](const dn::board::Frame& f) { return f.built; })) storyboardCheckpoint(-1);
                else if (own) rewound = storyboardRewind(b, action == "run_to" ? frame : -1);
            }
            keepStoryboard(b, step);
            if (own) m_doc.endUndo();
            if (rewound) {
                m_storyboard->setBoard(b);
                const QString also = b.rewoundLayers && b.rewoundViews ? qtr(" The layers and named views are back too.")
                                     : b.rewoundLayers                 ? qtr(" The layers are back too.")
                                     : b.rewoundViews                  ? qtr(" The named views are back too.")
                                                                       : QString();
                say((b.rewoundTo < 0 ? qtr("Storyboard: the model is back as it was before the first frame (%1 objects changed).", QString::number(b.rewoundObjects))
                                     : qtr("Storyboard: the model is back as it was after frame %1 (%2 objects changed).", QString::number(b.rewoundTo + 1),
                                           QString::number(b.rewoundObjects))) +
                    also);
            }
            const bool listening = m_storyboardWaitSeen.isValid() && m_storyboardWaitSeen.elapsed() < 3000;
            if (action == "confirm" && !listening)
                say(qtr("Storyboard confirmed, but no AI client is waiting on it: ask your AI client to build the storyboard."));
            else if (action == "confirm") say(qtr("Storyboard confirmed: the AI may build it."));
            else if (action == "run_to") say(qtr("Storyboard: build up to frame %1 asked of the AI.", QString::number(frame + 1)));
            else say(qtr("Storyboard handed to the AI."));
        };
    }
    dn::board::Board b = storyboard();
    if (b.images.empty())  // the active view's reference image, when there is one
        if (ViewportWidget* vp = activeViewport(); vp && vp->viewBitmap()) b.images.push_back(vp->viewBitmap()->path);
    m_storyboard->setBoard(b);
    m_storyboardText = dn::json::write(dn::board::boardJson(b));
}

// Card 39X3: the model put back to the state kept after frame rewindFrame(b, target) (or before the first frame) when the
// frames after it are to be built again; b says so (rewound_to), for the AI's next step. Part of the open undo step.
bool MainWindow::storyboardRewind(dn::board::Board& b, int target)
{
    const int was = b.rewoundTo, wasObjects = b.rewoundObjects;
    const bool wasLayers = b.rewoundLayers, wasViews = b.rewoundViews;
    b.rewoundTo = dn::board::Board::kNotRewound;
    const int to = dn::board::rewindFrame(b, target);
    if (to == dn::board::Board::kNotRewound) return false;
    // Card 39X4: kept in the document, so also after the file was saved and opened again.
    const auto it = m_doc.frameCheckpoints().find(to);
    if (it == m_doc.frameCheckpoints().end() || !it->second) return false;  // not kept (e.g. an older file): the AI takes it back itself
    const auto cp = it->second;  // held: putting the layers back must not drop it
    bool layers = false, views = false;
    b.rewoundObjects = dn::board::rewindModel(m_doc, *cp, &layers, &views);
    b.rewoundLayers = layers, b.rewoundViews = views;
    if (b.rewoundObjects == 0 && !layers && !views && was == to)  // already put back (asked again): as it was said
        b.rewoundObjects = wasObjects, b.rewoundLayers = wasLayers, b.rewoundViews = wasViews;
    b.rewoundTo = to;
    return true;
}

void MainWindow::storyboardCheckpoint(int frame) { dn::board::keepCheckpoint(m_doc, frame); }

// Card 39X3: Cmd+Z reaches the menu bar first on the Mac; while a frame's text is being typed in the storyboard window,
// it is the text's own undo.
bool MainWindow::storyboardMenuEdit(const QString& actionId)
{
    if (!m_storyboard || !toolWindowInFront(m_storyboard) || (actionId != u"edit.undo" && actionId != u"edit.redo")) return false;
    auto* ed = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
    if (!ed || !m_storyboard->isAncestorOf(ed)) return false;
    if (actionId == u"edit.undo") ed->undo();
    else ed->redo();
    return true;
}

void MainWindow::storyboardDocChanged()
{
    // (Card 39X4: a model read in brings its own checkpoints, read with the file; Document::reset cleared the old ones.)
    if (!m_storyboard || !m_storyboard->isVisible()) return;
    bool found = false;
    const std::string text = dn::documentTextValue(m_doc, dn::board::kStoryboardKey, &found);
    if (text == m_storyboardText) return;
    m_storyboardText = text;
    m_storyboard->setBoard(storyboard());
}

QJsonObject MainWindow::mcpStoryboardRequest(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("get"));
    dn::board::Board b = storyboard();
    auto answer = [&](const dn::board::Board& x, QJsonObject extra = {}) {
        extra["ok"] = true;
        extra["board"] = fromCore(dn::board::boardJson(x, false));
        return extra;
    };
    if (op == u"get") {
        if (req.value(QStringLiteral("waiting")).toBool()) m_storyboardWaitSeen.restart();  // an AI waits on the board
        return answer(b);
    }
    if (op == u"write") {
        std::string why;
        const auto in = dn::board::readBoard(toCore(req.value(QStringLiteral("board"))), &why);
        if (!in) return sbFail(QStringLiteral("board: %1").arg(QString::fromStdString(why)));
        std::vector<std::string> kept;
        dn::board::Board merged = dn::board::mergeAiWrite(b, *in, &kept);
        if (merged.images.empty())
            if (ViewportWidget* vp = activeViewport(); vp && vp->viewBitmap()) merged.images.push_back(vp->viewBitmap()->path);
        {
            const std::string step = QStringLiteral("[AI] %1").arg(qtr("Storyboard: the AI's draft")).toStdString();
            const bool own = !m_doc.recording();
            if (own) m_doc.beginUndo(step);
            if (std::none_of(merged.frames.begin(), merged.frames.end(), [](const dn::board::Frame& f) { return f.built; })) storyboardCheckpoint(-1);
            keepStoryboard(merged, step);
            if (own) m_doc.endUndo();
        }
        say(QStringLiteral("[AI] ") + qtr("Storyboard: %1 frames drawn; waiting for you to confirm.", QString::number(merged.frames.size())));
        if (req.value(QStringLiteral("show")).toBool(true)) showStoryboardLater();
        else if (m_storyboard) m_storyboard->setBoard(merged);
        QJsonArray k;
        for (const std::string& s : kept) k.append(QString::fromStdString(s));
        return answer(merged, {{"kept", k}});
    }
    // The user, 2026-11-25: before building, the AI writes how it reads each frame (method, targets), shown on the cards.
    if (op == u"methods") {
        const QJsonArray ms = req.value(QStringLiteral("methods")).toArray();
        if (ms.isEmpty()) return sbFail(QStringLiteral("methods: [{frame, method, targets}], one for each frame."));
        for (const QJsonValue& v : ms) {
            const QJsonObject m = v.toObject();
            const int i = m.value(QStringLiteral("frame")).toInt(-1);
            if (i < 0 || i >= int(b.frames.size())) return sbFail(QStringLiteral("methods: frame %1 is not a frame (0 to %2).").arg(i).arg(int(b.frames.size()) - 1));
            const QString method = m.value(QStringLiteral("method")).toString().trimmed();
            if (method.isEmpty()) return sbFail(QStringLiteral("methods: frame %1 has no method.").arg(i));
            b.frames[i].method = method.toStdString();
            b.frames[i].targets = m.value(QStringLiteral("targets")).toString().trimmed().toStdString();
        }
        // the user checks the reading before anything is built (unless they chose to build without confirming)
        if (!b.buildWithoutConfirm && b.state != "building") b.state = "review";
        ++b.revision;
        {
            const std::string step = QStringLiteral("[AI] %1").arg(qtr("Storyboard: the AI's reading of the frames")).toStdString();
            const bool own = !m_doc.recording();
            if (own) m_doc.beginUndo(step);
            if (std::none_of(b.frames.begin(), b.frames.end(), [](const dn::board::Frame& f) { return f.built; })) storyboardCheckpoint(-1);
            keepStoryboard(b, step);
            if (own) m_doc.endUndo();
        }
        if (m_storyboard) m_storyboard->setBoard(b);
        else showStoryboardLater();
        say(QStringLiteral("[AI] ") + qtr("Storyboard: the AI wrote how it reads %1 frames; check them and confirm to build.", QString::number(ms.size())));
        return answer(b);
    }
    if (op == u"set_state") {
        const std::string s = req.value(QStringLiteral("state")).toString().toStdString();
        if (s != "building" && s != "done" && s != "draft") return sbFail(QStringLiteral("state is building, done or draft (confirming is the user's)."));
        b.state = s;
        ++b.revision;
        {
            const std::string step = QStringLiteral("[AI] %1").arg(qtr("Storyboard: %1", QString::fromStdString(s))).toStdString();
            const bool own = !m_doc.recording();
            if (own) m_doc.beginUndo(step);
            if (s == "building" && std::none_of(b.frames.begin(), b.frames.end(), [](const dn::board::Frame& f) { return f.built; })) storyboardCheckpoint(-1);
            keepStoryboard(b, step);
            if (own) m_doc.endUndo();
        }
        if (m_storyboard) m_storyboard->setBoard(b);
        return answer(b);
    }
    if (op == u"frame_done") {
        const int frame = req.value(QStringLiteral("frame")).toInt(-1);
        if (frame < 0 || frame >= int(b.frames.size())) return sbFail(QStringLiteral("frame is a frame's index, from 0 (%1 frames).").arg(b.frames.size()));
        if (b.state == "review" || b.state == "draft" || b.state == "empty")
            return sbFail(QStringLiteral("the user has not confirmed yet (state %1): storyboard op=wait until they do.").arg(QString::fromStdString(b.state)));
        if (b.frames[frame].method.empty())
            return sbFail(QStringLiteral("frame %1 has no method yet: write how you read it first (storyboard op=methods methods=[{frame: %2, method, targets}]), "
                                         "so the user sees it on the card.").arg(frame + 1).arg(frame));
        ViewportWidget* vp = activeViewport();
        for (ViewportWidget* v : m_viewports)
            if (v->view() == ViewportWidget::View::Perspective) vp = v;
        if (!vp) return sbFail(QStringLiteral("No view to take the shot from."));
        const auto was = vp->viewState();
        QJsonObject cam = req.value(QStringLiteral("camera")).toObject();
        if (cam.isEmpty() && b.camera.isObject()) cam = fromCore(b.camera).toObject();
        if (cam.isEmpty()) {  // the first shot: the view as it is now, kept for the others (the same angle)
            const QJsonObject now = cameraJson(vp);
            for (const char* k : {"eye", "target", "lens", "up"})
                if (now.contains(QLatin1String(k))) cam[QLatin1String(k)] = now.value(QLatin1String(k));
        }
        if (!cam.isEmpty()) {
            const QString why = setCameraFromRequest(vp, cam);
            if (!why.isEmpty()) {
                vp->setViewState(was);
                return sbFail(QStringLiteral("camera: %1").arg(why));
            }
        }
        ViewportWidget::CaptureOptions o;
        o.width = 480, o.height = 320, o.hideSelection = true;
        QString why;
        const QImage shot = vp->capture(o, &why);
        vp->setViewState(was);
        if (shot.isNull()) return sbFail(QStringLiteral("The shot could not be taken: %1").arg(why));
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        shot.save(&buf, "PNG");
        b.frames[frame].result = png.toBase64().toStdString();
        b.frames[frame].built = true;
        b.frames[frame].stale = false;
        if (!b.camera.isObject()) b.camera = toCore(cam);
        if (b.state == "confirmed" || b.state == "run_to") b.state = "building";
        if (frame + 1 == int(b.frames.size()) || dn::board::firstToRun(b, int(b.frames.size()) - 1) < 0) b.state = "done";
        ++b.revision;
        b.rewoundTo = dn::board::Board::kNotRewound;
        {
            // Card 39X4: the checkpoint is part of the step, so undoing "frame N built" takes it away too.
            const std::string step = QStringLiteral("[AI] %1").arg(qtr("Storyboard: frame %1 built", QString::number(frame + 1))).toStdString();
            const bool own = !m_doc.recording();
            if (own) m_doc.beginUndo(step);
            storyboardCheckpoint(frame);  // card 39X3: the model after this frame, to come back to when later frames are built again
            keepStoryboard(b, step);
            if (own) m_doc.endUndo();
        }
        if (m_storyboard) m_storyboard->setBoard(b);
        // Card 39X4: what the checkpoints add to the file now (only what the model does not hold).
        int stored = 0;
        const size_t bytes = dn::board::encodeCheckpoints(m_doc, &stored).size();
        return answer(b, {{"shot", QStringLiteral("%1 x %2").arg(shot.width()).arg(shot.height())}, {"checkpoint", true},
                          {"checkpoints_file_bytes", double(bytes)}, {"checkpoints_stored_objects", stored}});
    }
    return sbFail(QStringLiteral("op is get, write, set_state or frame_done."));
}

// The user's actions as the window does them, for tests (cmd storyboard_ui through the control socket; not MCP's).
QJsonObject MainWindow::storyboardUiRequest(const QJsonObject& req)
{
    if (!m_storyboard || !m_storyboard->isVisible()) ensureStoryboard();
    showStoryboardLater();
    StrategyBoard* w = m_storyboard;
    const QString act = req.value(QStringLiteral("action")).toString();
    const dn::board::Board& b = w->board();
    auto lineIndex = [&](const QString& id) {
        for (int i = 0; i < int(b.lines.size()); ++i)
            if (QString::fromStdString(b.lines[i].id) == id) return i;
        return -1;
    };
    if (act == u"move_point") {
        const int li = req.value(QStringLiteral("line")).isString() ? lineIndex(req.value(QStringLiteral("line")).toString()) : req.value(QStringLiteral("line")).toInt(-1);
        const QJsonArray to = req.value(QStringLiteral("to")).toArray();
        if (li < 0 || to.size() != 2) return sbFail(QStringLiteral("move_point: line (id or index), point, to [x, y]"));
        w->userMovePoint(li, req.value(QStringLiteral("point")).toInt(), QPointF(to.at(0).toDouble(), to.at(1).toDouble()));
    } else if (act == u"set_frame") {
        const int f = req.value(QStringLiteral("frame")).toInt(-1);
        if (f < 0 || f >= int(b.frames.size())) return sbFail(QStringLiteral("set_frame: frame"));
        const dn::board::Frame& fr = b.frames[f];
        auto pick = [&](const char* key, const std::string& was) {
            return req.contains(QLatin1String(key)) ? req.value(QLatin1String(key)).toString() : QString::fromStdString(was);
        };
        w->userSetFrame(f, pick("title", fr.title), pick("does", fr.does), pick("method", fr.method), pick("targets", fr.targets));
    } else if (act == u"add_line") {
        QVector<QPointF> pts;
        for (const auto& p : req.value(QStringLiteral("points")).toArray()) pts.push_back(QPointF(p.toArray().at(0).toDouble(), p.toArray().at(1).toDouble()));
        w->userAddLine(req.value(QStringLiteral("frame")).toInt(), pts, req.value(QStringLiteral("curve")).toBool(true), req.value(QStringLiteral("closed")).toBool());
    } else if (act == u"add_frame") {
        w->userAddFrame(req.value(QStringLiteral("at")).toInt(int(b.frames.size())));
    } else if (act == u"delete_frame") {
        w->userDeleteFrame(req.value(QStringLiteral("frame")).toInt(-1));
    } else if (act == u"move_frame") {
        w->userMoveFrame(req.value(QStringLiteral("from")).toInt(-1), req.value(QStringLiteral("to")).toInt(-1));
    } else if (act == u"confirm" || act == u"hand_over" || act == u"run_to") {
        w->userAsk(act.toStdString(), req.value(QStringLiteral("frame")).toInt(-1));
    } else if (act == u"build_without_confirm") {
        w->userSetBuildWithoutConfirm(req.value(QStringLiteral("on")).toBool(true));
    } else if (act == u"type_frame_text") {
        // The user's way since 2026-11-25: a click on a frame's text, typing, then Enter (or Escape): sent as real mouse and
        // key events to the card and its text field.
        const int f = req.value(QStringLiteral("frame")).toInt(-1);
        QWidget* card = w->findChild<QWidget*>(QStringLiteral("frame%1").arg(f));
        if (!card) return sbFail(QStringLiteral("type_frame_text: no frame %1").arg(f));
        const QPointF at(150, 160);  // inside the card's text area
        QMouseEvent press(QEvent::MouseButtonPress, at, card->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(card, &press);
        for (int i = 0; i < 5; ++i) QApplication::processEvents();
        auto* ed = w->findChild<QPlainTextEdit*>(QStringLiteral("frameText"));
        if (!ed || !ed->isVisible()) return sbFail(QStringLiteral("type_frame_text: the click did not open the text field"));
        ed->selectAll();
        ed->insertPlainText(req.value(QStringLiteral("text")).toString());
        const bool esc = req.value(QStringLiteral("key")).toString() == u"escape";
        QKeyEvent key(QEvent::KeyPress, esc ? Qt::Key_Escape : Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(ed, &key);
        for (int i = 0; i < 5; ++i) QApplication::processEvents();
    } else if (act == u"continue_last") {  // the "Continue the last storyboard" button
        if (!storyboardOpenFile(storyboardLastPath())) return sbFail(QStringLiteral("continue_last: no last storyboard"));
    } else if (act == u"open_file") {
        if (!storyboardOpenFile(req.value(QStringLiteral("path")).toString())) return sbFail(QStringLiteral("open_file: not a storyboard"));
    } else if (act == u"status") {  // what the window's header says
        if (auto* l = w->findChild<QLabel*>(QStringLiteral("status"))) return {{"ok", true}, {"status", l->text()},
            {"continue", w->findChild<QWidget*>(QStringLiteral("continueLast")) != nullptr},
            {"ai_request", w->aiRequest()}};
        return sbFail(QStringLiteral("status: no header"));
    } else if (act == u"click_board") {
        const QJsonArray at = req.value(QStringLiteral("at")).toArray();
        w->userClickBoard(QPointF(at.at(0).toDouble(), at.at(1).toDouble()));
        for (int i = 0; i < 5; ++i) QApplication::processEvents();
    } else if (act == u"drag_frame") {  // card 39X3: a card dragged with real mouse events to the gap before card `slot`
        const int f = req.value(QStringLiteral("frame")).toInt(-1), slot = req.value(QStringLiteral("slot")).toInt(-1);
        if (f < 0 || f >= int(b.frames.size()) || slot < 0 || slot > int(b.frames.size()))
            return sbFail(QStringLiteral("drag_frame: frame (index) and slot (the gap before that card, 0 to %1)").arg(b.frames.size()));
        for (int i = 0; i < 5; ++i) QApplication::processEvents();  // the window shown and laid out
        const int marker = w->userDragFrame(f, slot);
        keepStoryboard(w->board(), qtr("Storyboard").toStdString());
        return {{"ok", true}, {"board", fromCore(dn::board::boardJson(w->board(), false))}, {"selected_frame", w->selectedFrame()}, {"marker_x", marker},
                {"undo", QString::fromStdString(m_doc.undoName())}};
    } else if (act == u"key") {  // card 39X3: a key pressed in the window (real key events): undo, redo
        const QString k = req.value(QStringLiteral("key")).toString();
        if (k != u"undo" && k != u"redo") return sbFail(QStringLiteral("key: undo or redo"));
        QWidget* to = QApplication::focusWidget();
        if (!to || !w->isAncestorOf(to)) to = w;
        const Qt::KeyboardModifiers mods = k == u"redo" ? (Qt::ControlModifier | Qt::ShiftModifier) : Qt::KeyboardModifiers(Qt::ControlModifier);
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Z, mods);
        QApplication::sendEvent(to, &press);
        QKeyEvent release(QEvent::KeyRelease, Qt::Key_Z, mods);
        QApplication::sendEvent(to, &release);
        for (int i = 0; i < 5; ++i) QApplication::processEvents();
        return {{"ok", true}, {"board", fromCore(dn::board::boardJson(w->board(), false))}, {"undo", QString::fromStdString(m_doc.undoName())},
                {"redo", QString::fromStdString(m_doc.redoName())}, {"objects", int(m_doc.objects().size())}};
    } else if (act == u"model") {  // card 39X4: the model as the checkpoints keep it (objects, layer table, named views), for tests
        auto round1 = [](double v) { return std::round(v * 10) / 10; };
        QJsonArray objs, layers, views;
        for (const dn::Object& o : m_doc.objects()) {
            const ON_BoundingBox bb = o.geometry ? o.geometry->BoundingBox() : ON_BoundingBox();
            objs.append(QJsonObject{{"type", o.geometry ? int(o.geometry->ObjectType()) : 0},
                                    {"layer", o.layer >= 0 && o.layer < int(m_doc.layers().size()) ? QString::fromStdString(m_doc.layers()[size_t(o.layer)].name) : QString()},
                                    {"min", QJsonArray{round1(bb.m_min.x), round1(bb.m_min.y), round1(bb.m_min.z)}},
                                    {"max", QJsonArray{round1(bb.m_max.x), round1(bb.m_max.y), round1(bb.m_max.z)}}});
        }
        for (const dn::Layer& l : m_doc.layers())
            layers.append(QJsonObject{{"name", QString::fromStdString(l.name)}, {"color", QColor(l.color.Red(), l.color.Green(), l.color.Blue()).name()},
                                      {"on", l.visible}, {"locked", l.locked}});
        for (const dn::NamedView& v : m_doc.namedViews()) {
            const ON_3dPoint e = v.view.m_vp.CameraLocation();
            views.append(QJsonObject{{"name", QString::fromStdString(v.name)}, {"eye", QJsonArray{round1(e.x), round1(e.y), round1(e.z)}}});
        }
        QJsonArray frames;
        for (const auto& [f, cp] : m_doc.frameCheckpoints()) frames.append(f);
        return {{"ok", true}, {"objects", objs}, {"layers", layers}, {"current_layer", m_doc.currentLayer()}, {"named_views", views},
                {"checkpoints", frames}, {"undo", QString::fromStdString(m_doc.undoName())}};
    } else if (act == u"select_frame") {
        w->selectFrame(req.value(QStringLiteral("frame")).toInt(-1));
    } else if (act == u"mode") {
        w->setMode(req.value(QStringLiteral("side")).toBool() ? StrategyBoard::Mode::SideBySide : StrategyBoard::Mode::Overlay);
    } else if (act == u"grab") {  // the window drawn into a PNG (tests' screenshots)
        QApplication::processEvents();
        QImage img(w->size() * 2, QImage::Format_ARGB32_Premultiplied);
        img.setDevicePixelRatio(2);
        img.fill(Qt::transparent);
        {
            QPainter p(&img);
            w->render(&p);
        }
        const QString path = req.value(QStringLiteral("path")).toString();
        if (path.isEmpty() || !img.save(path)) return sbFail(QStringLiteral("grab: path (a .png to write)"));
    } else if (act != u"show") {
        return sbFail(QStringLiteral("action: move_point, set_frame, add_line, add_frame, delete_frame, move_frame, confirm, hand_over, run_to, "
                                     "build_without_confirm, select_frame, type_frame_text, click_board, drag_frame, key, model, continue_last, open_file, status, mode, grab, show"));
    }
    keepStoryboard(w->board(), qtr("Storyboard").toStdString());  // (each action above made its own step already)
    return {{"ok", true}, {"board", fromCore(dn::board::boardJson(w->board(), false))}, {"selected_frame", w->selectedFrame()},
            {"undo", QString::fromStdString(m_doc.undoName())}, {"objects", int(m_doc.objects().size())}};
}
