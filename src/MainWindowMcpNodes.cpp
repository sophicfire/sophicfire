// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 27D (docs/commands/mcp_ai_modeling.md): the node editor and Python scripts for MCP clients. The window's side:
// - the gate: `nodes` ops that only read are Read Only, those that change the graph are Modeling; a graph file saved or
//   opened, a script node's code, and a command node of a file command need Full and the user's yes each time (as file
//   commands do); `script` (run_script) needs Full and is asked about each time. Card 38C: a graph opened with no script
//   or file-command nodes is not asked about (as Open); save_as (the model to a path) is Full and asked once.
// - `nodes` through MCP: the editor's own request (nodesControl), answered compactly: each node's ports with their types
//   and values, links shown on the inputs they feed.
// - `nodes_kinds` (find kinds by words, with their ports) and `describe_node` (a kind's guide, core/NodeGuides.h).
// - `script`: a Python script run as the Script Editor runs one (python3, the dnurbs module, the control channel), its
//   output kept for the client to read back (action=status) while the window goes on.

#include "MainWindow.h"
#include "core/CommandSearch.h"
#include "Language.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <QElapsedTimer>
#include <QCoreApplication>
#include <QAbstractButton>
#include <algorithm>
#include <set>
#include <unordered_set>

#include "ControlServer.h"
#include "McpNodesExplain.h"  // card 40E
#include "NodeCanvas.h"  // card 40E: copy gives the selection's text
#include "NodeEditor.h"
#include "core/NodeGuides.h"
#include "core/nodes/Lengths.h"  // card 46A
#include "core/nodes/ModelRefs.h"  // card 37A
#include "core/nodes/GraphBuild.h"    // card 34E
#include "core/nodes/GraphMeasure.h"  // card 34E
#include "core/NodeKindLookup.h"  // card 44F
#include "core/nodes/Json.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/ScriptNode.h"
#include "core/nodes/NodeFile.h"  // card 38C: a graph file read before asking about it
#include "core/nodes/NodeRefs.h"  // card 38C
#include "core/nodes/NodeAi.h"  // card NODEAI
#include "core/PausedDomains.h"  // card PAUSEAI
#include "NodeWedgeWindow.h"  // card 44E
#include "core/nodes/NodeCache.h"  // card 44E: the cache folder
#include "core/nodes/Subnet.h"    // card 44F
#include "core/nodes/LoopPair.h"  // card 72B

#include <QFileInfo>

using namespace dn::nodes;

QJsonObject graphMapperJson(const Node& n);  // MainWindowNodes.cpp

namespace {

QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }

QString tierWord(int t) { return t <= 0 ? QStringLiteral("Read") : t == 1 ? QStringLiteral("Modeling") : QStringLiteral("Full"); }

// The ops an MCP client may use, by what they need.
const QStringList& readOps()
{
    static const QStringList ops = {QStringLiteral("state"), QStringLiteral("kinds"), QStringLiteral("progress"), QStringLiteral("templates"),
                                    QStringLiteral("profile"),  // card 40I
                                    QStringLiteral("find"),    QStringLiteral("problems"),  // card 40J
                                    QStringLiteral("data"),  // card 40K
                                    // Card 40E: a graph described for explaining it, a port's hover text, the example list.
                                    QStringLiteral("explain"), QStringLiteral("tip"), QStringLiteral("examples"),
                                    QStringLiteral("handles"),  // card 44D: a node's viewport handles and their values
                                    QStringLiteral("assetparams"),  // card 44F: what a subnet can show as parameters
                                    QStringLiteral("image")};  // card NODEIMG: the graph as a picture (into the temporary folder)
    return ops;
}
const QStringList& modelingOps()
{
    static const QStringList ops = {QStringLiteral("open"),   QStringLiteral("add"),     QStringLiteral("set"),    QStringLiteral("connect"),
                                    QStringLiteral("disconnect"), QStringLiteral("remove"), QStringLiteral("move"), QStringLiteral("preview"),
                                    QStringLiteral("select"), QStringLiteral("group"),   QStringLiteral("pick"),   QStringLiteral("undo"),
                                    QStringLiteral("redo"),   QStringLiteral("bake"),    QStringLiteral("stop"),   QStringLiteral("close"),
                                    QStringLiteral("prop"),   QStringLiteral("modifier"), QStringLiteral("cancel"), QStringLiteral("limits"),
                                    // Card 34E (docs/commands/ai_freeform.md): a graph in one call, templates, parameters by
                                    // name; subnets (Cluster) through MCP.
                                    QStringLiteral("build"),  QStringLiteral("template"), QStringLiteral("params"), QStringLiteral("subnet"),
                                    QStringLiteral("explode"), QStringLiteral("enter"),  QStringLiteral("exit"),   QStringLiteral("rename"),
                                    QStringLiteral("reference"),  // card 37A: model objects into the graph
                                    QStringLiteral("pickpoints"),  // card NPICK: a Pick Points node's picks, Points by Region's rule
                                    QStringLiteral("watch"),  // card 40K: a bubble on a port
                                    QStringLiteral("freeze"),  // card 40L: keep nodes' results
                                    // Card 40E: comment frames, the control channel's bypass / align / duplicate / copy /
                                    // paste (never the system clipboard), an example opened, a script saved as a node kind.
                                    QStringLiteral("comment"), QStringLiteral("bypass"), QStringLiteral("align"),
                                    QStringLiteral("collapse"),  // card 58F: drawn as their title bars
                                    QStringLiteral("duplicate"), QStringLiteral("copy"), QStringLiteral("paste"),
                                    QStringLiteral("example"), QStringLiteral("savekind"),
                                    QStringLiteral("wedge"),  // card 44E: many variants of the graph compared
                                    QStringLiteral("asset"), QStringLiteral("assetupdate"),  // card 44F: a My Node with parameters, a newer version
                                    QStringLiteral("reroute"), QStringLiteral("dissolve"),  // card 44F: wire dots
                                    QStringLiteral("save_tool"),  // card 71F: the graph saved as a tool (a command)
                                    QStringLiteral("tool_inputs"),  // card TOOL-IF: what a tool of this graph can take and report
                                    QStringLiteral("loop_storyboard"),  // card 72B: a loop's kept rounds as storyboard frames
                                    QStringLiteral("loop_round"),  // card 77J: which round a loop's inside shows
                                    QStringLiteral("ui"),  // card 72A: the graph's own window
                                    QStringLiteral("physics")};  // card 72D: a Live Solver's step / grab / release / residuals
    return ops;
}

// A value as the editor reads it: text; numbers and lists of them written out (';' between several).
QString valueText(const QJsonValue& v)
{
    if (v.isString()) return v.toString();
    if (v.isDouble()) return QString::number(v.toDouble(), 'g', 12);
    if (v.isBool()) return v.toBool() ? QStringLiteral("Yes") : QStringLiteral("No");
    if (v.isArray()) {
        const QJsonArray a = v.toArray();
        // [x, y, z] of numbers is one point; anything else is several values.
        const bool point = (a.size() == 2 || a.size() == 3) && std::all_of(a.begin(), a.end(), [](const QJsonValue& x) { return x.isDouble(); });
        QStringList parts;
        for (const auto& x : a) parts << valueText(x);
        return parts.join(point ? QStringLiteral(",") : QStringLiteral(";"));
    }
    return {};
}

// What an output holds, short: "Point x5: 0,0,0; 2,0,0; 4,0,0 ..."
QString outputText(const Data& d, Type t)
{
    QString s = QString::fromLatin1(typeName(t));
    if (d.size() != 1) s += QStringLiteral(" x%1").arg(d.size());
    if (d.empty()) return s;
    QStringList first;
    for (size_t i = 0; i < d.size() && i < 4; ++i) first << QString::fromStdString(toText(d[i]));
    return s + QStringLiteral(": ") + first.join(QStringLiteral("; ")) + (d.size() > 4 ? QStringLiteral(" ...") : QString());
}

// One node, compact: its ports with their types; an input's value, or the output that feeds it.
QJsonObject nodeRow(const Graph& g, const Node& n, const dn::Document* doc = nullptr)
{
    const NodeKind* k = findKind(n.kind);
    QJsonObject o{{"id", qint64(n.id)}, {"kind", QString::fromStdString(n.kind)}};
    if (!k) return o;
    o["name"] = QString::fromStdString(k->name);
    // Card N-G1: a port's modifiers, written after it ("Points:Point [graft] <- 3.Points").
    auto modsText = [](const std::map<std::string, unsigned>& m, const std::string& port) {
        const auto it = m.find(port);
        if (it == m.end() || !it->second) return QString();
        QStringList w;
        for (const std::string& x : modifierWords(it->second)) w << QString::fromStdString(x).toLower();
        return QStringLiteral(" [%1]").arg(w.join(u','));
    };
    QJsonArray ins;
    for (const Port& p : k->inputs) {
        QString s = QString::fromStdString(p.name) + u':' + QString::fromLatin1(typeName(p.type)) + modsText(n.inputMods, p.name);
        // Card 38A: every link into it, in wiring order ("<- 3.Curve + 5.Curve").
        if (const auto wires = g.linksInto(n.id, p.name); !wires.empty()) {
            QStringList w;
            for (const Link& l : wires) w << QStringLiteral("%1.%2").arg(qint64(l.from)).arg(QString::fromStdString(l.out));
            s += QStringLiteral(" <- ") + w.join(QStringLiteral(" + "));
            // Card 40M: drawn as stubs only, still linked; 41A: faint too (both set with op=prop key=wire.<input>).
            if (const std::string w = n.prop("wire." + p.name); w == "hidden" || w == "faint") s += QStringLiteral(" [wire=%1]").arg(QString::fromStdString(w));
        } else {
            QStringList v;
            for (const Value& x : g.inputData(n.id, p.name)) v << QString::fromStdString(toText(x));
            if (v.isEmpty() || (v.size() == 1 && v[0].isEmpty())) s += QStringLiteral(" = (empty)");
            else s += QStringLiteral(" = ") + (v.size() > 6 ? (v.mid(0, 6).join(QStringLiteral("; ")) + QStringLiteral(" ...")) : v.join(QStringLiteral("; ")));
        }
        ins.append(s);
    }
    o["in"] = ins;
    const NodeState* st = g.state(n.id);
    QJsonArray outs;
    for (size_t i = 0; i < k->outputs.size(); ++i) {
        const Port& p = k->outputs[i];
        QString line = QString::fromStdString(p.name) + modsText(n.outputMods, p.name) + u':' +
                       (st && i < st->outputs.size() ? outputText(st->outputs[i], p.type) : QString::fromLatin1(typeName(p.type)) + QStringLiteral(" (not computed)"));
        // N-B: a tree says how it is split: "in 6 branches {0;0}:6 {0;1}:6 ..." (each run's list a branch of its own).
        if (st && i < st->trees.size() && st->trees[i].branches.size() > 1) {
            const auto& bs = st->trees[i].branches;
            QStringList parts;
            for (size_t b = 0; b < bs.size() && b < 3; ++b)
                parts << QString::fromStdString(pathText(bs[b].path)) + u':' + QString::number(bs[b].items.size());
            line += QStringLiteral(" | in %1 branches %2%3").arg(bs.size()).arg(parts.join(u' '), bs.size() > 3 ? QStringLiteral(" ...") : QString());
        }
        outs.append(line);
    }
    o["out"] = outs;
    if (!n.preview) o["preview"] = false;
    if (n.bypass) o["bypass"] = true;
    if (n.frozen) o["frozen"] = true;  // card 40L: keeps its result (not computed again)
    if (n.prop("display.template") == "1") o["template"] = true;  // card 44F: drawn see-through as a reference, not baked
    {  // card 44F: a saved node on an earlier version than its kind's latest
        int v = 0;
        const std::string base = dn::nodes::assetBaseKey(n.kind, &v);
        if (const int latest = v ? dn::nodes::assetVersion(base) : 0; latest > v) {
            o["version"] = v;
            o["latest_version"] = latest;
            o["update"] = QStringLiteral("nodes op=assetupdate id=%1 makes it version %2").arg(qint64(n.id)).arg(latest);
        }
    }
    if (st && !st->error.empty()) o["error"] = QString::fromStdString(st->error);
    if (st && !st->warnings.empty()) {
        QJsonArray w;
        for (const std::string& x : st->warnings) w.append(QString::fromStdString(x));
        o["warnings"] = w;
    }
    if (st && !st->notes.empty()) {  // card N-G1: what it did as asked, worth knowing (not a warning)
        QJsonArray w;
        for (const std::string& x : st->notes) w.append(QString::fromStdString(x));
        o["notes"] = w;
    }
    // Card N-G1: the settings it keeps beside its inputs (a value list's items, a slider's range ...), each cut to 200
    // characters; a graph mapper's curve as its own object (type, params, points, domain).
    QJsonObject props;
    for (const auto& [key, text] : n.props) {
        QString t = QString::fromStdString(text);
        if (t.size() > 200) t = t.left(200) + QStringLiteral(" ... (%1 characters)").arg(t.size());
        props[QString::fromStdString(key)] = t;
    }
    if (!props.isEmpty()) o["props"] = props;
    if (n.kind == "input.graphmapper") o["graph"] = graphMapperJson(n);
    if (doc && n.kind == dn::nodes::kPickKind) {  // card 37A: what it holds, and their object ids
        std::vector<dn::ObjectId> ids;
        const auto s = dn::nodes::summarizeRefs(n, *doc, &ids);
        QStringList list;
        for (size_t i = 0; i < ids.size() && i < 30; ++i) list << QString::number(qint64(ids[i]));
        if (ids.size() > 30) list << QStringLiteral("...");
        o["holds"] = QString::fromStdString(s.text) + (list.isEmpty() ? QString() : QStringLiteral(" (ids %1)").arg(list.join(u',')));
    }
    return o;
}

// Card 34E: the ops that change the graph; their answers say what the change did to the graph's results.
bool changesGraph(const QString& op)
{
    static const QStringList ops = {QStringLiteral("set"),    QStringLiteral("connect"), QStringLiteral("disconnect"), QStringLiteral("remove"),
                                    QStringLiteral("modifier"), QStringLiteral("prop"),  QStringLiteral("undo"),       QStringLiteral("redo"),
                                    QStringLiteral("pick"),   QStringLiteral("explode"), QStringLiteral("reference"),
                                    QStringLiteral("freeze"),  // card 40L: thawed, a node computes again
                                    QStringLiteral("bypass"), QStringLiteral("paste"), QStringLiteral("duplicate")};  // card 40E
    return ops.contains(op);
}

// Card NODEAI (docs/commands/nodes_for_ai.md): the edits whose answer lists only the nodes they touched (full=true: every
// node, as before). The ops that go into or out of a subnet, or build one, keep the whole level.
const QStringList& touchOps()
{
    static const QStringList ops = {QStringLiteral("set"),     QStringLiteral("connect"), QStringLiteral("disconnect"), QStringLiteral("remove"),
                                    QStringLiteral("move"),    QStringLiteral("preview"), QStringLiteral("freeze"),     QStringLiteral("modifier"),
                                    QStringLiteral("prop"),    QStringLiteral("pick"),    QStringLiteral("reference"),  QStringLiteral("bypass"),
                                    QStringLiteral("paste"),   QStringLiteral("duplicate"), QStringLiteral("undo"),     QStringLiteral("redo"),
                                    QStringLiteral("select"),  QStringLiteral("group"),   QStringLiteral("script"),     QStringLiteral("align"),
                                    QStringLiteral("comment"), QStringLiteral("reroute"), QStringLiteral("dissolve")};
    return ops;
}

QJsonArray textArray(const std::vector<std::string>& lines)
{
    QJsonArray a;
    for (const std::string& l : lines) a.append(QString::fromStdString(l));
    return a;
}

// A Qt JSON value as the core's (through its text).
std::optional<dn::json::Value> coreJson(const QJsonValue& v)
{
    const QByteArray text = v.isObject() ? QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact)
                            : v.isArray() ? QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact)
                                          : QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact).mid(1).chopped(1);
    return dn::json::parse(text.toStdString());
}

// Card NODEIMG: whether a picture of the graph goes into the temporary folder (no path: a file there), which needs no
// more than Read Only; anywhere else it is a file written for the user (Full, asked once, as save_as).
bool imageInTemp(const QString& given)
{
    const QString path = given.trimmed();
    if (path.isEmpty()) return true;
    if (!QFileInfo(path).isAbsolute()) return false;
    const QString folder = QFileInfo(QFileInfo(path).absolutePath()).canonicalFilePath();
    if (folder.isEmpty()) return false;
    for (const QString& t : {QDir::tempPath(), QStringLiteral("/tmp")}) {
        const QString root = QFileInfo(t).canonicalFilePath();
        if (!root.isEmpty() && (folder == root || folder.startsWith(root + u'/'))) return true;
    }
    return false;
}

// Card 38C: where save_as writes: a full path, .3dm added when it has no suffix, in a folder that is there. Empty and
// `why` when it cannot be used (before the user is asked).
QString modelSavePath(const QString& given, QString* why)
{
    QString path = given.trimmed();
    if (path.size() > 1 && path.startsWith(u'"') && path.endsWith(u'"')) path = path.mid(1, path.size() - 2);
    if (path.startsWith(QStringLiteral("~/"))) path = QDir::home().filePath(path.mid(2));
    const QFileInfo fi(path);
    if (path.isEmpty() || !fi.isAbsolute()) {
        *why = QStringLiteral("save_as takes path, the model's full path (\"/Users/me/models/tower.3dm\"), not \"%1\".").arg(given);
        return {};
    }
    if (fi.suffix().isEmpty()) path += QStringLiteral(".3dm");
    else if (fi.suffix().compare(QStringLiteral("3dm"), Qt::CaseInsensitive) != 0) {
        *why = QStringLiteral("save_as writes a .3dm model, not .%1: other formats are run_command Export (Full; Sophicfire asks the user).").arg(fi.suffix());
        return {};
    }
    if (!QFileInfo(fi.absolutePath()).isDir()) {
        *why = QStringLiteral("save_as: there is no folder %1.").arg(fi.absolutePath());
        return {};
    }
    if (QFileInfo(path).isDir()) {
        *why = QStringLiteral("save_as: %1 is a folder.").arg(path);
        return {};
    }
    return QFileInfo(path).absoluteFilePath();
}

}  // namespace

QString MainWindow::mcpRefused(const QString& usual) const
{
    if (headless() && m_headlessRefused) return headlessRefusedText();  // card 60D: nobody to ask
    if (!m_mcpAskTimedOut) return usual;
    return QStringLiteral("Nobody answered Sophicfire's question within %1 s, so it was not allowed: the user must confirm this in Sophicfire "
                          "(this Sophicfire waits at most ai/askSeconds for an answer).")
        .arg(m_mcpAskTimedOut);
}

bool MainWindow::mcpAsk(const QString& title, const QString& question, const QString& detail, const QString& said)
{
    // Card 60D: headless, nobody to ask: allowed only for a file in the folders it was started with.
    if (headless()) {
        m_mcpAskTimedOut = 0;
        return headlessAllows(said, detail);
    }
    if (mcpAskBox(title, question, detail, said, QString()) != 1) return false;
    say(qtr("[AI] allowed by the user: %1").arg(said));
    return true;
}

int MainWindow::mcpAskBox(const QString& title, const QString& question, const QString& detail, const QString& said, const QString& thirdButton)
{
    // The client waits while the user decides (as for file commands).
    m_mcpAsking = true;
    QMessageBox box(QMessageBox::Question, title, question, QMessageBox::Yes | QMessageBox::No, this);
    box.setDefaultButton(QMessageBox::No);
    box.setInformativeText(detail);  // the code or the file, in plain type under the question
    box.setObjectName(QStringLiteral("mcpAsk"));
    // 2026-12-24: a third answer (mcpAskWrite: "Yes, and new files in this folder").
    QAbstractButton* third = thirdButton.isEmpty() ? nullptr : box.addButton(thirdButton, QMessageBox::YesRole);
    if (third) third->setObjectName(QStringLiteral("mcpAskFolder"));
    // A DNURBS window, not the system's alert: the same for the user, and its buttons can be pressed through the control
    // channel in tests (a native alert's are not the widgets the channel sees).
    box.setOption(QMessageBox::Option::DontUseNativeDialog);
    // Waited for by the clock, not with exec(): an answer given through the control channel arrives inside a nested
    // processEvents, which can swallow the dialog loop's wake-up and leave exec() blocked until some other event comes.
    box.setWindowModality(Qt::ApplicationModal);
    box.open();
    // Card N-A (docs/commands/node_editor_gh.md): a DNURBS with nobody to answer (a test instance sets ai/askSeconds) closes
    // the question unanswered after that many seconds instead of waiting for ever; 0 (the default): it waits for the user.
    const int askSeconds = QSettings().value(QStringLiteral("ai/askSeconds"), 0).toInt();
    m_mcpAskTimedOut = 0;
    QElapsedTimer waited;
    waited.start();
    while (box.isVisible()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (m_control) m_control->serveAnswered();  // batch 31C: the client asking get_state meanwhile
        QThread::msleep(5);
        if (askSeconds > 0 && waited.elapsed() > qint64(askSeconds) * 1000 && box.isVisible()) {
            m_mcpAskTimedOut = askSeconds;
            box.reject();
            say(qtr("[AI] nobody answered within %1 s: not allowed (%2).").arg(askSeconds).arg(said));
            break;
        }
    }
    m_mcpAsking = false;
    if (!box.clickedButton()) return 0;
    if (third && box.clickedButton() == third) return 2;
    return box.standardButton(box.clickedButton()) == QMessageBox::Yes ? 1 : 0;
}

bool MainWindow::mcpWriteFree(const QStringList& paths) const
{
    if (headless() || paths.isEmpty() || m_mcpWriteFolders.isEmpty()) return false;
    for (const QString& p : paths) {
        const QString c = canonicalFile(p);
        if (QFileInfo(c).isDir()) return false;
        bool in = false;
        for (const QString& f : m_mcpWriteFolders) in = in || c.startsWith(f.endsWith(QLatin1Char('/')) ? f : f + QLatin1Char('/'));
        if (!in || (QFileInfo::exists(c) && !m_mcpWrittenFiles.contains(c))) return false;
    }
    return true;
}

bool MainWindow::mcpAskWrite(const QString& title, const QString& question, const QString& detail, const QString& said, QStringList paths)
{
    m_mcpWriteNote.clear();
    if (headless()) return mcpAsk(title, question, detail, said);  // card 60D: the folders it was started with decide
    if (paths.isEmpty()) paths = askedPaths(said, detail);
    QStringList files, folders;
    for (const QString& p : paths) {
        const QString c = canonicalFile(p);
        if (QFileInfo(c).isDir()) {  // a folder written into (many files): asked about each time
            files.clear();
            break;
        }
        files << c;
        const QString dir = QFileInfo(c).absolutePath();
        if (!folders.contains(dir)) folders << dir;
    }
    if (files.isEmpty()) return mcpAsk(title, question, detail, said);  // no whole path to go by
    auto inAllowed = [&](const QString& c) {
        for (const QString& f : m_mcpWriteFolders)
            if (c.startsWith(f.endsWith(QLatin1Char('/')) ? f : f + QLatin1Char('/'))) return true;
        return false;
    };
    // Not asked: every file is in a folder the user allowed for this session, and is new or the AI's own from this session.
    if (mcpWriteFree(files)) {
        for (const QString& c : files) m_mcpWrittenFiles.insert(c);
        m_mcpAskTimedOut = 0;
        m_mcpWriteNote = QStringLiteral("Not asked: the user allowed this folder for this session.");
        say(qtr("[AI] not asked (the folder is allowed for this session): %1").arg(said));
        return true;
    }
    // A file that was there before this session is asked about by itself, even in an allowed folder: no third answer then.
    bool theirs = false;
    for (const QString& c : files) theirs = theirs || (QFileInfo::exists(c) && !m_mcpWrittenFiles.contains(c));
    bool allIn = true;
    for (const QString& c : files) allIn = allIn && inAllowed(c);
    const bool offer = !allIn;
    QString more = detail;
    if (offer)
        more += (more.isEmpty() ? QString() : QStringLiteral("\n\n")) +
                qtr("\"Yes, and new files in this folder\": until Sophicfire quits or the MCP permission is changed, an AI client may also write "
                    "new files in %1 (and its subfolders) without this question. A file that is already there is still asked about, unless "
                    "an AI client wrote it in this session.")
                    .arg(folders.join(QStringLiteral(", ")));
    else if (theirs)
        more += (more.isEmpty() ? QString() : QStringLiteral("\n\n")) +
                qtr("Asked although this folder is allowed for this session: the file is already there and was not written by an AI client in this session.");
    const int answer = mcpAskBox(title, question, more, said, offer ? qtr("Yes, and new files in this folder") : QString());
    if (answer == 0) return false;
    for (const QString& c : files) m_mcpWrittenFiles.insert(c);
    if (answer == 2) {
        for (const QString& f : folders)
            if (!m_mcpWriteFolders.contains(f)) m_mcpWriteFolders << f;
        m_mcpWriteNote = QStringLiteral("The user allowed %1 for this session: new files there (and files you wrote in this session) are now saved and "
                                        "exported without asking; a file that was there before is still asked about.")
                             .arg(folders.join(QStringLiteral(", ")));
        say(qtr("[AI] allowed by the user, and new files in %1 for this session: %2").arg(folders.join(QStringLiteral(", ")), said));
    } else {
        say(qtr("[AI] allowed by the user: %1").arg(said));
    }
    return true;
}

namespace {
// Card 58F: a build's Python code the user allowed (the gate asked, as op=script does); the build then takes its script.*
// props. Cleared when the build is done.
bool s_buildCodeAllowed = false;

// The Python code a build gives script nodes through props script.code (script.js nodes and ports alone are not code).
QString buildPythonCode(const QJsonObject& req, const Graph* g)
{
    QString code;
    for (const auto& v : req.value(QStringLiteral("nodes")).toArray()) {
        const QJsonObject n = v.toObject();
        const QJsonObject props = n.value(QStringLiteral("props")).toObject();
        if (!props.contains(QStringLiteral("script.code"))) continue;
        const QString kind = n.value(QStringLiteral("kind")).toString();
        if (kind == QLatin1String(kJsScriptKind)) continue;
        if (kind.isEmpty() && g) {  // a node there already, changed by name or id: JavaScript is sandboxed
            const QJsonValue ref = n.contains(QStringLiteral("id")) ? n.value(QStringLiteral("id")) : n.value(QStringLiteral("name"));
            const std::string r = ref.isString() ? ref.toString().toStdString() : std::to_string(ref.toVariant().toULongLong());
            if (const Node* there = g->node(resolveNodeRef(*g, r, nullptr)); there && isJsScriptNode(*there)) continue;
        }
        code += props.value(QStringLiteral("script.code")).toString() + u'\n';
    }
    return code;
}
}  // namespace

std::optional<QJsonObject> MainWindow::mcpNodesGate(const QJsonObject& req, const QString& cmd, int tier, bool& mine)
{
    mine = cmd == u"nodes" || cmd == u"nodes_kinds" || cmd == u"describe_node" || cmd == u"script" || cmd == u"save_as";
    if (!mine) return std::nullopt;
    if (cmd == u"nodes_kinds" || cmd == u"describe_node") return std::nullopt;  // Read Only
    const QString full = QStringLiteral("Sophicfire gives this MCP client %1 permission; it needs Full (the user can change it in Sophicfire: Tools > MCP Permissions).").arg(tierWord(tier));
    if (cmd == u"save_as") {
        // Card 38C (docs/commands/batch38_nodes_from_gh.md): the model saved to a given path in one call: Full, the user
        // asked once in DNURBS (as SaveAs is), no file window to drive. A path that cannot be used is refused first.
        if (tier < 2) return fail(QStringLiteral("Saving the model to a file: %1").arg(full));
        QString why;
        const QString path = modelSavePath(req.value(QStringLiteral("path")).toString(), &why);
        if (path.isEmpty()) return fail(why);
        if (m_runner.active() && !m_aiOwns)  // saving ends a running command: not the user's own
            return fail(QStringLiteral("The user is running %1: not saved (ask them, or wait).").arg(QString::fromStdString(m_runner.runningName())));
        const bool replaces = QFileInfo::exists(path);
        m_mcpFileAsk = QStringLiteral("waiting for the user to allow in Sophicfire: save_as %1").arg(path);
        const bool allowed = mcpAskWrite(qtr("AI wants to save a file"),
                                    (replaces ? qtr("An AI client connected through MCP wants to save this model (%1 objects) as this file, replacing "
                                                    "the file there. This window then works on that file. Allow it?")
                                              : qtr("An AI client connected through MCP wants to save this model (%1 objects) as this file. This "
                                                    "window then works on that file. Allow it?"))
                                        .arg(m_doc.objects().size()),
                                    path, QStringLiteral("SaveAs ") + path);
        if (allowed) m_mcpFileAsk = (m_mcpWriteNote.startsWith(QStringLiteral("Not asked")) ? QStringLiteral("not asked (the folder is allowed for this session): SaveAs %1") : QStringLiteral("the user allowed: SaveAs %1")).arg(path);
        else if (m_mcpAskTimedOut)
            m_mcpFileAsk = QStringLiteral("nobody answered within %1 s, not allowed (the user must confirm it in Sophicfire): SaveAs %2").arg(m_mcpAskTimedOut).arg(path);
        else m_mcpFileAsk = QStringLiteral("the user did not allow: SaveAs %1").arg(path);
        if (!allowed) return fail(mcpRefused(QStringLiteral("The user did not allow saving the model as %1.").arg(path)));
        return std::nullopt;
    }
    if (cmd == u"script") {
        const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("run"));
        if (tier < 2) return fail(QStringLiteral("Running a script: %1").arg(full));
        if (action != u"run") return std::nullopt;
        const QString code = req.value(QStringLiteral("code")).toString();
        if (code.trimmed().isEmpty()) return fail(QStringLiteral("run_script: no code."));
        QStringList lines = code.split(u'\n');
        const int shown = int(lines.size());
        if (lines.size() > 25) lines = lines.mid(0, 25) << QStringLiteral("...");
        QString detail = lines.join(u'\n');
        if (shown > 25) detail += QLatin1Char('\n') + qtr("(%1 lines; the first 25 are shown.)").arg(shown);
        if (!mcpAsk(qtr("AI wants to run a Python script"),
                    qtr("An AI client connected through MCP wants to run this Python script. It can do anything a program on this computer "
                        "can (read and write files, use the network) and works Sophicfire through the control channel. Allow it?"),
                    detail, qtr("a Python script (%1 lines)").arg(shown)))
            return fail(mcpRefused(QStringLiteral("The user did not allow the script.")));
        return std::nullopt;
    }
    // nodes
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("open"));
    if (op == u"image" && !imageInTemp(req.value(QStringLiteral("path")).toString())) {
        // Card NODEIMG: a picture written outside the temporary folder is a file for the user: Full, asked once.
        if (tier < 2) return fail(QStringLiteral("Writing the node graph's picture outside the temporary folder: %1 (leave out path= for a temporary file).").arg(full));
        const QString path = req.value(QStringLiteral("path")).toString().trimmed();
        if (!QFileInfo(path).isAbsolute()) return fail(QStringLiteral("nodes image takes path, the picture's full path (not \"%1\"), or no path for a temporary file.").arg(path));
        if (!QFileInfo(QFileInfo(path).absolutePath()).isDir()) return fail(QStringLiteral("nodes image: there is no folder %1.").arg(QFileInfo(path).absolutePath()));
        m_mcpFileAsk = QStringLiteral("waiting for the user to allow in Sophicfire: nodes image %1").arg(path);
        const bool allowed = mcpAskWrite(qtr("AI wants to save a file"),
                                    (QFileInfo::exists(path) ? qtr("An AI client connected through MCP wants to save a picture of the node graph to this file, "
                                                                   "replacing the file there. Allow it?")
                                                             : qtr("An AI client connected through MCP wants to save a picture of the node graph to this file. Allow it?")),
                                    path, QStringLiteral("nodes image ") + path);
        m_mcpFileAsk = (allowed ? QStringLiteral("the user allowed: nodes image ") : QStringLiteral("not allowed: nodes image ")) + path;
        if (!allowed) return fail(mcpRefused(QStringLiteral("The user did not allow saving the node graph's picture to %1.").arg(path)));
        return std::nullopt;
    }
    if (readOps().contains(op)) return std::nullopt;
    // Card 58F: build with a Python script node's code (props script.code): as op=script, Full and the user's yes, once
    // for the whole build, the code shown. (It was refused: "given with op=script".)
    s_buildCodeAllowed = false;
    if (op == u"build" && tier >= 1)
        if (const QString text = buildPythonCode(req, nodeEditor(false) ? &nodeEditor(false)->graph() : nullptr); !text.isEmpty()) {
            if (tier < 2) return fail(QStringLiteral("A script node's code runs Python: %1 (script.js nodes take their code in build at Modeling).").arg(full));
            if (!mcpAsk(qtr("AI wants to run a Python script"),
                        qtr("An AI client connected through MCP wants to give a script node this Python code. It runs each time the graph "
                            "computes and can do anything a program on this computer can. Allow it?"),
                        text.left(2000), qtr("a script node's code")))
                return fail(mcpRefused(QStringLiteral("The user did not allow the script node's code.")));
            s_buildCodeAllowed = true;
        }
    // Card 38C: op=script with only inputs / outputs changes ports, not code: Modeling, as op=set.
    bool code = (op == u"script" && req.contains(QStringLiteral("code"))) ||
                (op == u"prop" && req.value(QStringLiteral("key")).toString().startsWith(QStringLiteral("script.")));
    // Card 38A: a JavaScript script node's code runs sandboxed in DNURBS (no files, network or programs): Modeling, not asked.
    if (code)
        if (NodeEditorWindow* ed = nodeEditor(false)) {
            const QJsonValue idv = req.value(QStringLiteral("id"));
            const std::string ref = idv.isString() ? idv.toString().toStdString() : std::to_string(idv.toVariant().toULongLong());
            if (const Node* n = ed->graph().node(resolveNodeRef(ed->graph(), ref, nullptr)); n && isJsScriptNode(*n)) code = false;
        }
    // Card 43B: Element Python's Code input is Python (the node runs only code typed into it, never code through a wire):
    // setting it is as op=script's code.
    // Card NODEAI: the port as nodesControl reads it (any case, a node's only input when none is named).
    if (!code && op == u"set")
        if (NodeEditorWindow* ed = nodeEditor(false)) {
            const QJsonValue idv = req.value(QStringLiteral("id"));
            const std::string ref = idv.isString() ? idv.toString().toStdString() : std::to_string(idv.toVariant().toULongLong());
            if (const Node* n = ed->graph().node(resolveNodeRef(ed->graph(), ref, nullptr)); n && n->kind == "attr.python")
                if (const NodeKind* k = ed->graph().kindOf(n->id))
                    code = dn::nodes::resolvePort(*k, false, req.value(QStringLiteral("port")).toString().trimmed().toStdString(), nullptr) == "Code";
        }
    const bool ports = op == u"script" && !code;
    const bool file = op == u"save" || op == u"load";
    if (!modelingOps().contains(op) && !code && !ports && !file) {
        // Card NODEAI: the nearest ops first ("conect": did you mean connect?).
        std::vector<std::string> all;
        for (const QStringList* l : {&readOps(), &modelingOps()})
            for (const QString& o : *l) all.push_back(o.toStdString());
        for (const char* o : {"save", "load", "script"}) all.push_back(o);
        return fail(QStringLiteral("nodes op %1 is not offered through MCP%2 (ops: %3, %4, save, load, script; describe_tool nodes op=NAME tells one).")
                        .arg(op, QString::fromStdString(dn::nodes::didYouMean(op.toStdString(), all)), readOps().join(u' '), modelingOps().join(u' ')));
    }
    if (tier < 1)
        return fail(QStringLiteral("That changes the node graph: Sophicfire gives this MCP client Read Only permission (the user can change it in Sophicfire: Tools > MCP Permissions)."));
    if (file) {
        // Card 38C (docs/commands/batch38_nodes_from_gh.md): one call, at most one question. A path that cannot be used
        // is refused before asking; opening a graph with no Python script nodes and no file-command nodes is like opening
        // a model (Full: no question, as Open); otherwise the question names those nodes. Saving asks once.
        if (tier < 2) return fail(QStringLiteral("Saving or opening a node graph file: %1").arg(full));
        const QString path = req.value(QStringLiteral("path")).toString().trimmed();
        if (path.isEmpty() || !QFileInfo(path).isAbsolute())
            return fail(QStringLiteral("nodes %1 takes path, the .dnnodes file's full path (not \"%2\").").arg(op, path));
        if (op == u"save") {
            if (!QFileInfo(QFileInfo(path).absolutePath()).isDir())
                return fail(QStringLiteral("nodes save: there is no folder %1.").arg(QFileInfo(path).absolutePath()));
            const bool replaces = QFileInfo::exists(path);
            const int count = nodeEditor(false) ? int(nodeEditor(false)->graph().nodes().size()) : 0;
            m_mcpFileAsk = QStringLiteral("waiting for the user to allow in Sophicfire: nodes save %1").arg(path);
            const bool allowed = mcpAskWrite(qtr("AI wants to save a file"),
                                        (replaces ? qtr("An AI client connected through MCP wants to save the node graph (%1 nodes) to this file, "
                                                        "replacing the file there. Allow it?")
                                                  : qtr("An AI client connected through MCP wants to save the node graph (%1 nodes) to this file. Allow it?"))
                                            .arg(count),
                                        path, QStringLiteral("nodes save ") + path);
            m_mcpFileAsk = (allowed ? QStringLiteral("the user allowed: nodes save ") : QStringLiteral("not allowed: nodes save ")) + path;
            if (!allowed) return fail(mcpRefused(QStringLiteral("The user did not allow saving the node graph to %1.").arg(path)));
            return std::nullopt;
        }
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return fail(QStringLiteral("nodes load: cannot read %1 (%2).").arg(path, f.errorString()));
        Graph probe;
        std::string why;
        if (!readGraph(f.readAll().toStdString(), probe, &why))
            return fail(QStringLiteral("nodes load: %1 is not a node graph Sophicfire can read: %2").arg(path, QString::fromStdString(why)));
        const dn::nodes::GraphRisks risks =
            dn::nodes::graphRisks(probe, [this](const std::string& c) { return isFileCommand(QString::fromStdString(c)); });
        if (!risks.any()) {
            m_mcpFileAsk = QStringLiteral("run without asking (Full permission; no script or file nodes): nodes load %1").arg(path);
            say(qtr("[AI] opens the node graph %1 (%2 nodes, no script or file nodes): without asking (Full permission).")
                    .arg(QFileInfo(path).fileName())
                    .arg(risks.nodes));
            return std::nullopt;
        }
        QStringList detail{path};
        for (const std::string& s : risks.scripts) detail << QString::fromStdString(s);
        for (const std::string& s : risks.fileCommands) detail << QString::fromStdString(s);
        if (detail.size() > 21) detail = detail.mid(0, 21) << qtr("(and %1 more)").arg(detail.size() - 21);
        QStringList what;
        if (!risks.scripts.empty()) what << qtr("%1 Python script nodes (they run each time the graph computes and can do anything a program on this computer can)").arg(risks.scripts.size());
        if (!risks.fileCommands.empty()) what << qtr("%1 nodes that run file commands").arg(risks.fileCommands.size());
        m_mcpFileAsk = QStringLiteral("waiting for the user to allow in Sophicfire: nodes load %1").arg(path);
        const bool allowed = mcpAsk(qtr("AI wants to open a node graph"),
                                    qtr("An AI client connected through MCP wants to open this node graph file (%1 nodes) in the node editor, "
                                        "in place of the graph there (Undo in the editor brings that back). It has %2, listed below. Allow it?")
                                        .arg(risks.nodes)
                                        .arg(what.join(qtr(" and "))),
                                    detail.join(u'\n'), QStringLiteral("nodes load ") + path);
        m_mcpFileAsk = (allowed ? QStringLiteral("the user allowed: nodes load ") : QStringLiteral("not allowed: nodes load ")) + path;
        if (!allowed) return fail(mcpRefused(QStringLiteral("The user did not allow opening %1 (it has script or file-command nodes).").arg(path)));
        return std::nullopt;
    }
    if (code) {
        if (tier < 2) return fail(QStringLiteral("A script node's code runs Python: %1").arg(full));
        QString text = op == u"script" ? req.value(QStringLiteral("code")).toString() : req.value(QStringLiteral("value")).toString();
        if (op == u"set" && text.isEmpty() && req.value(QStringLiteral("values")).isArray())
            for (const auto& x : req.value(QStringLiteral("values")).toArray()) text += x.toString() + u'\n';
        if (!mcpAsk(qtr("AI wants to run a Python script"),
                    qtr("An AI client connected through MCP wants to give a script node this Python code. It runs each time the graph "
                        "computes and can do anything a program on this computer can. Allow it?"),
                    text.left(2000), qtr("a script node's code")))
            return fail(mcpRefused(QStringLiteral("The user did not allow the script node's code.")));
        return std::nullopt;
    }
    // Card 40E: a Python node kind saved runs its code whenever a node of it computes: Full and the user's yes, as op=script.
    // A JavaScript one is sandboxed (Modeling). Pasted text with Python script or file-command nodes is refused here (it
    // would run them without the question op=load asks).
    if (op == u"savekind") {
        QString code;
        if (saveKindIsPython(nodeEditor(true), req, &code)) {
            if (tier < 2) return fail(QStringLiteral("A Python node kind runs Python whenever it computes: %1 (language=javascript is Modeling).").arg(full));
            if (!mcpAsk(qtr("AI wants to save a Python node"),
                        qtr("An AI client connected through MCP wants to save this Python code as a node kind in My Nodes. It runs each time a "
                            "node of that kind computes and can do anything a program on this computer can. Allow it?"),
                        code.left(2000), qtr("a Python node kind")))
                return fail(mcpRefused(QStringLiteral("The user did not allow saving the Python node kind.")));
        }
        return std::nullopt;
    }
    if (op == u"paste") {
        const QString text = req.value(QStringLiteral("text")).toString();
        if (text.trimmed().isEmpty())
            return fail(QStringLiteral("nodes paste takes text= (what op=copy gave); the system clipboard is not read through MCP."));
        Graph probe;
        std::string why;
        if (!readGraph(text.toStdString(), probe, &why)) return fail(QStringLiteral("paste: the text is not node graph text: %1").arg(QString::fromStdString(why)));
        if (dn::nodes::graphRisks(probe, [this](const std::string& c) { return isFileCommand(QString::fromStdString(c)); }).any())
            return fail(QStringLiteral("paste: the text has Python script or file-command nodes; save it to a file and use nodes load (it asks the user)."));
        return std::nullopt;
    }
    if (op == u"add") {
        // A command node of a file command (Export, Save ...) writes files: as the command itself would be.
        const NodeKind* k = findKind(req.value(QStringLiteral("kind")).toString().toStdString());
        if (k && !k->command.empty() && isFileCommand(QString::fromStdString(k->command))) {
            if (tier < 2) return fail(QStringLiteral("%1 works with files: %2").arg(QString::fromStdString(k->command), full));
            if (!mcpAsk(qtr("AI wants to use a file command"),
                        qtr("An AI client connected through MCP wants to run:\n\n%1\n\nAllow it?").arg(QStringLiteral("NodeEditor: ") + QString::fromStdString(k->command)),
                        QString(), QString::fromStdString(k->command)))
                return fail(mcpRefused(QStringLiteral("The user did not allow %1.").arg(QString::fromStdString(k->command))));
        }
    }
    return std::nullopt;
}

QJsonObject MainWindow::mcpNodesRequest(const QJsonObject& reqIn, const QString& cmd)
{
    if (cmd == u"save_as") {  // card 38C: allowed by the gate (Full, the user's yes); written as SaveAs writes
        QString why;
        const QString path = modelSavePath(reqIn.value(QStringLiteral("path")).toString(), &why);
        if (path.isEmpty()) return fail(why);
        if (m_runner.active()) m_runner.input(dn::Input::escape());  // as SaveAs: saving ends a command running here
        if (!saveTo(path)) return fail(QStringLiteral("Could not save %1 (the command history says why).").arg(path));
        return {{"ok", true},
                {"saved", path},
                {"bytes", qint64(QFileInfo(path).size())},
                {"objects", int(m_doc.objects().size())},
                {"note", QStringLiteral("This Sophicfire window now works on that file (its title, Save).")}};
    }
    if (cmd == u"nodes_kinds" || (cmd == u"nodes" && reqIn.value(QStringLiteral("op")).toString() == u"kinds")) {
        if (reqIn.value(QStringLiteral("common")).toBool()) return {{"ok", true}, {"table", QString::fromStdString(dn::kindLookupText())}};  // card 44F
        const QString q = reqIn.value(QStringLiteral("query")).toString(reqIn.value(QStringLiteral("filter")).toString()).trimmed();
        const int limit = std::clamp(reqIn.value(QStringLiteral("limit")).toInt(20), 1, 300);
        // Batch 31C: words scored as find_commands does; card N-G3: the search is core's (dn::searchNodeKinds), the
        // weak matches of a query of several words left out.
        auto hits = dn::searchNodeKinds(q.toStdString());
        // Card PAUSEAI: kinds of domains paused for AI clients are not found.
        hits.erase(std::remove_if(hits.begin(), hits.end(), [](const auto& h) { return dn::paused::nodeKindDomain(h.kind->key) != nullptr; }), hits.end());
        QJsonArray out;
        for (size_t i = 0; i < hits.size() && int(i) < limit; ++i) {
            const NodeKind& k = *hits[i].kind;
            QJsonObject e{{"key", QString::fromStdString(k.key)},
                          {"name", QString::fromStdString(k.name)},
                          {"category", QString::fromStdString(k.category)},
                          {"in", QString::fromStdString(dn::nodePortsText(k, true))},
                          {"out", QString::fromStdString(dn::nodePortsText(k, false))}};
            const dn::NodeGuide* g = dn::findNodeGuide(k.key);
            e["guide"] = g && dn::nodeGuideCovers(*g, k.key);
            const std::string what = g && g->kind == k.key ? g->what : kindDescription(k.key);
            if (!what.empty()) e["what"] = QString::fromStdString(what);
            out.append(e);
        }
        return {{"ok", true}, {"found", int(hits.size())}, {"kinds", out}};
    }
    if (cmd == u"describe_node") {
        const QString name = reqIn.value(QStringLiteral("kind")).toString().trimmed();
        if (name.isEmpty()) return fail(QStringLiteral("describe_node: no kind."));
        const NodeKind* k = findKind(name.toStdString());
        const dn::NodeGuide* g = dn::findNodeGuide(name.toStdString());
        if (!k && g) k = findKind(g->kind);
        if (!k)
            for (const NodeKind& x : nodeKinds())
                if (QString::fromStdString(x.name).compare(name, Qt::CaseInsensitive) == 0 && !kindPrivate(x.key) && !kindHidden(x.key)) {
                    k = &x;
                    break;
                }
        if (!k) return fail(QStringLiteral("No node kind %1 (nodes_kinds finds kinds by words).").arg(name));
        if (!g || !dn::nodeGuideCovers(*g, k->key)) g = dn::findNodeGuide(k->key);  // card N-G3: by key (a command node's general guide)
        if (g && dn::nodeGuideCovers(*g, k->key)) return {{"ok", true}, {"guide", QString::fromStdString(dn::nodeGuideJson(*g, *k, ON::UnitScale(ON::LengthUnitSystem::Meters, m_doc.units())))}};
        // Card 44F: a saved node (My Nodes): its version, inputs, parameters by group (label, range, default, what), outputs.
        if (const std::string asset = dn::nodes::assetDescriptionJson(k->key); !asset.empty()) return {{"ok", true}, {"guide", QString::fromStdString(asset)}};
        const std::string what = kindDescription(k->key);
        return {{"ok", true},
                {"message", QStringLiteral("No guide yet for %1 (%2). What it does: %3\ninputs: %4\noutputs: %5")
                                .arg(QString::fromStdString(k->key), QString::fromStdString(k->name),
                                     what.empty() ? QStringLiteral("(no description)") : QString::fromStdString(what),
                                     QString::fromStdString(dn::nodePortsText(*k, true)), QString::fromStdString(dn::nodePortsText(*k, false)))}};
    }
    if (cmd == u"script") {
        const QString action = reqIn.value(QStringLiteral("action")).toString(QStringLiteral("run"));
        const bool running = m_mcpScript && m_mcpScript->state() != QProcess::NotRunning;
        if (action == u"status")
            return {{"ok", true}, {"run", m_mcpScriptRun}, {"running", running}, {"output", m_mcpScriptOut}, {"ended", m_mcpScriptEnd}};
        if (action == u"stop") {
            if (running) {
                m_mcpScript->kill();
                m_mcpScript->waitForFinished(2000);
            }
            return {{"ok", true}, {"run", m_mcpScriptRun}, {"running", false}, {"output", m_mcpScriptOut}, {"ended", m_mcpScriptEnd}};
        }
        if (action != u"run") return fail(QStringLiteral("script: action is run, status or stop."));
        if (running) return fail(QStringLiteral("A script from the AI client is still running (action=status, or stop)."));
        const QString lang = reqIn.value(QStringLiteral("language")).toString(QStringLiteral("python")).toLower();
        if (lang != u"python") return fail(QStringLiteral("run_script: only language python."));
        const QString python = pythonExecutable();
        if (python.isEmpty()) return fail(QStringLiteral("No python3 found on this computer (Sophicfire setting scripting/python)."));
        if (!m_scriptTemp) m_scriptTemp = new QTemporaryDir(QDir::temp().filePath(QStringLiteral("dnurbs-scripts-XXXXXX")));
        if (!m_scriptTemp->isValid()) return fail(QStringLiteral("Cannot make a temporary folder for the script."));
        const QString lib = m_scriptTemp->filePath(QStringLiteral("lib"));
        QDir().mkpath(lib);
        {
            QFile in(QStringLiteral(":/scripting/dnurbs.py"));
            QFile out(QDir(lib).filePath(QStringLiteral("dnurbs.py")));
            if (in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly | QIODevice::Truncate)) out.write(in.readAll());
        }
        ++m_mcpScriptRun;
        const QString file = m_scriptTemp->filePath(QStringLiteral("ai_script_%1.py").arg(m_mcpScriptRun));
        {
            QFile out(file);
            if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(reqIn.value(QStringLiteral("code")).toString().toUtf8()) < 0)
                return fail(QStringLiteral("Cannot write the script to %1.").arg(file));
        }
        delete m_mcpScript;
        m_mcpScript = new QProcess(this);
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("DNURBS_CONTROL_SOCKET"), m_control ? m_control->path() : QString());
        const QString oldPath = env.value(QStringLiteral("PYTHONPATH"));
        env.insert(QStringLiteral("PYTHONPATH"), oldPath.isEmpty() ? lib : lib + u':' + oldPath);
        env.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
        env.insert(QStringLiteral("PYTHONDONTWRITEBYTECODE"), QStringLiteral("1"));
        m_mcpScript->setProcessEnvironment(env);
        const QString work = scriptsFolder();
        QDir().mkpath(work);
        m_mcpScript->setWorkingDirectory(work);
        m_mcpScript->setProcessChannelMode(QProcess::MergedChannels);
        m_mcpScriptOut.clear();
        m_mcpScriptEnd.clear();
        QProcess* p = m_mcpScript;
        connect(p, &QProcess::readyReadStandardOutput, this, [this, p] {
            if (p != m_mcpScript) return;
            m_mcpScriptOut += QString::fromUtf8(p->readAllStandardOutput());
            if (m_mcpScriptOut.size() > 200000) m_mcpScriptOut = QStringLiteral("(earlier output cut)\n") + m_mcpScriptOut.right(150000);
        });
        connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus status) {
            if (p != m_mcpScript) return;
            m_mcpScriptOut += QString::fromUtf8(p->readAllStandardOutput());
            m_mcpScriptEnd = status == QProcess::CrashExit ? QStringLiteral("stopped or crashed") : QStringLiteral("exit code %1").arg(code);
            say(qtr("[AI] script ended (%1).").arg(m_mcpScriptEnd));
        });
        connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
            if (p == m_mcpScript && e == QProcess::FailedToStart) m_mcpScriptEnd = QStringLiteral("could not start %1").arg(p->program());
        });
        say(qtr("[AI] script started (%1 lines).").arg(reqIn.value(QStringLiteral("code")).toString().count(u'\n') + 1));
        p->start(python, {QStringLiteral("-u"), file});
        return {{"ok", true}, {"run", m_mcpScriptRun}, {"python", python}};
    }

    // ---- card 34E (docs/commands/ai_freeform.md): templates, a graph in one request, parameters by name ----------
    const QString opIn = reqIn.value(QStringLiteral("op")).toString(QStringLiteral("open"));
    if (cmd == u"nodes" && opIn == u"templates") {
        QJsonArray list;
        for (const auto& t : dn::nodes::graphTemplates())
            list.append(QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(dn::nodes::templateJson(t)))).object());
        return {{"ok", true},
                {"how", QStringLiteral("nodes op=template name=NAME params={...} (clear=true empties the graph first; bake=true bakes it); "
                                       "later nodes op=params values={...} [bake=true replace=true] changes it and says what changed.")},
                {"templates", list}};
    }
    if (cmd == u"nodes" && (opIn == u"build" || opIn == u"template" || opIn == u"params")) return mcpNodesBuild(reqIn, opIn);
    // ---- card 40E (docs/commands/batch40_plan.md): explain, examples, a script saved as a kind, frames, copy ---------
    if (cmd == u"nodes" && opIn == u"examples") return nodeExamplesJson();
    if (cmd == u"nodes" && opIn == u"explain") {
        NodeEditorWindow* e = nodeEditor(true);
        QElapsedTimer t;
        t.start();
        while (e->computing() && t.elapsed() < 1000 * std::clamp(reqIn.value(QStringLiteral("wait_s")).toDouble(60), 0.0, 600.0)) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QThread::msleep(2);
        }
        QJsonObject r = nodesExplain(e, reqIn);
        if (e->computing()) r["computing"] = true;
        return r;
    }
    if (cmd == u"nodes" && opIn == u"savekind") return nodesSaveKind(nodeEditor(true), reqIn);
    if (cmd == u"nodes" && opIn == u"example") {
        const QString name = reqIn.value(QStringLiteral("name")).toString();
        const NodeExample* ex = findNodeExample(name);
        if (!ex) {
            QStringList names;
            for (const NodeExample& x : nodeExamples()) names << x.key;
            return fail(QStringLiteral("No example \"%1\" (examples: %2; op=examples lists them with what each shows).").arg(name, names.join(QStringLiteral(", "))));
        }
        NodeEditorWindow* e = nodeEditor(true);
        // Shown after this answer (a window shown during a request answers it as "opened").
        if (reqIn.value(QStringLiteral("show")).toBool(true)) {
            auto* later = new QTimer(this);
            later->setInterval(50);
            connect(later, &QTimer::timeout, this, [this, later, e, n = 0]() mutable {
                if (m_control && m_control->answering() && ++n < 200) return;  // still answering: wait (at most 10 s)
                later->stop();
                later->deleteLater();
                if (m_nodeEditor == e) {
                    e->show();
                    e->raise();
                }
            });
            later->start();
        }
        QJsonObject l{{"op", "load"}, {"path", ex->file}};
        if (reqIn.contains(QStringLiteral("wait_s"))) l["wait_s"] = reqIn.value(QStringLiteral("wait_s"));
        const QJsonObject r = nodesControl(l);
        if (!r.value(QStringLiteral("ok")).toBool()) return r;
        QJsonObject o = nodesExplain(e, {});
        o["example"] = ex->key;
        o["title"] = ex->title;
        o["what"] = ex->what;
        if (!ex->tutorials.isEmpty()) o["tutorials"] = QJsonArray::fromStringList(ex->tutorials);
        say(qtr("[AI] opened the node example %1.").arg(ex->title));
        return o;
    }
    if (cmd == u"nodes" && opIn == u"copy") {
        // The selection's text (paste text= puts it back), not through the system clipboard.
        NodeEditorWindow* e = nodeEditor(true);
        std::vector<NodeId> ids;
        for (const auto& x : reqIn.value(QStringLiteral("ids")).toArray()) {
            std::string why;
            const NodeId id = x.isString() ? resolveNodeRef(e->graph(), x.toString().toStdString(), &why) : NodeId(x.toVariant().toULongLong());
            if (!e->graph().node(id)) return fail(QStringLiteral("copy ids: no node %1.").arg(x.toVariant().toString()));
            ids.push_back(id);
        }
        if (!ids.empty()) e->selectNodes(ids);
        QString text = e->canvas()->selectionText();
        if (const QJsonDocument d = QJsonDocument::fromJson(text.toUtf8()); d.isObject())  // one line: easy to hand back
            text = QString::fromUtf8(d.toJson(QJsonDocument::Compact));
        if (text.isEmpty()) return fail(QStringLiteral("copy: nothing selected (ids=[...])."));
        return {{"ok", true}, {"nodes", int(e->selectedNodes().size())}, {"text", text},
                {"next", QStringLiteral("nodes paste text=<this> [x y] adds a copy (the system clipboard is not used).")}};
    }

    // Card 71F: the node editor's graph saved as a tool, a command of its own (MainWindowNodeTools.cpp).
    if (reqIn.value(QStringLiteral("op")).toString() == u"save_tool") {
        QJsonObject r = reqIn;
        r.remove(QStringLiteral("graph"));  // always the node editor's graph
        return saveNodeTool(r, true);
    }
    if (reqIn.value(QStringLiteral("op")).toString() == u"tool_inputs") return nodeToolInputsRequest(reqIn);  // card TOOL-IF
    if (reqIn.value(QStringLiteral("op")).toString() == u"loop_storyboard") return loopStoryboardRequest(reqIn);  // card 72B
    if (reqIn.value(QStringLiteral("op")).toString() == u"loop_round") return loopRoundRequest(reqIn);  // card 77J
    if (reqIn.value(QStringLiteral("op")).toString() == u"ui") return nodeUiRequest(reqIn, true);  // card 72A (MainWindowNodeUi.cpp)
    // Card 44E (docs/commands/nodes_wedge.md): many variants of the graph computed and compared; files go to the cache folder.
    if (reqIn.value(QStringLiteral("op")).toString() == u"wedge")
        return wedgeRequest(nodeEditor(true), reqIn, QString::fromStdString(dn::nodes::cacheFolder()) + QStringLiteral("/wedge_export"));
    // `nodes` through MCP: the editor's request, answered compactly.
    QJsonObject req = reqIn;
    if (req.contains(QStringLiteral("value"))) {
        // N-B: a JSON list (or text that is one) gives one value per element, so ';' inside an element ("{0;0;4}") stays.
        QJsonValue v = req.value(QStringLiteral("value"));
        if (v.isString() && v.toString().trimmed().startsWith(u'[')) {
            const QJsonDocument d = QJsonDocument::fromJson(v.toString().toUtf8());
            if (d.isArray()) v = d.array();
        }
        const QJsonArray a = v.toArray();
        const bool onePoint = (a.size() == 2 || a.size() == 3) && std::all_of(a.begin(), a.end(), [](const QJsonValue& x) { return x.isDouble(); });
        if (v.isArray() && !onePoint) {  // [x, y, z] of numbers stays one point
            QJsonArray each;
            for (const auto& x : a) each.append(valueText(x));
            req["values"] = each;
        }
        req["value"] = valueText(v);
    }
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("open"));
    if (op == u"open" && !req.value(QStringLiteral("show")).toBool(true)) req["op"] = QStringLiteral("state");
    // Card 58G (item 22): bake id=6 bakes node 6 only (as ids=[6]); without an id or ids it bakes every node shown.
    if (op == u"bake" && !req.contains(QStringLiteral("ids")) && req.contains(QStringLiteral("id"))) {
        const QJsonValue id = req.value(QStringLiteral("id"));
        req["ids"] = id.isArray() ? id.toArray() : QJsonArray{id};
        req.remove(QStringLiteral("id"));
    }
    if (op == u"comment") {
        // Card 40E: title / text (the control channel's name / note), colour or color; a frame changed keeps what is not given.
        if (req.contains(QStringLiteral("title"))) req["name"] = req.value(QStringLiteral("title"));
        if (req.contains(QStringLiteral("text"))) req["note"] = req.value(QStringLiteral("text"));
        if (req.contains(QStringLiteral("color")) && !req.contains(QStringLiteral("colour"))) req["colour"] = req.value(QStringLiteral("color"));
        if (req.contains(QStringLiteral("colour")) && !req.value(QStringLiteral("colour")).toString().startsWith(u'#'))
            return fail(QStringLiteral("comment colour is #rrggbb."));
        NodeEditorWindow* e = nodeEditor(true);
        if (req.contains(QStringLiteral("group"))) {
            const int gid = req.value(QStringLiteral("group")).toVariant().toInt();
            const Group* found = nullptr;
            for (const Group& gr : e->graph().groups())
                if (gr.id == gid) found = &gr;
            if (!found) return fail(QStringLiteral("comment group=%1: no such frame (op=state lists groups; op=explain lists frames).").arg(gid));
            if (req.value(QStringLiteral("delete_frame")).toBool()) {
                e->edit(qtr("Remove Frame"), [&] { e->graph().removeGroup(gid); });
                QJsonObject o{{"ok", true}, {"removed_frame", gid}};
                return o;
            }
            if (!req.contains(QStringLiteral("name"))) req["name"] = QString::fromStdString(found->name);
            if (!req.contains(QStringLiteral("note"))) req["note"] = QString::fromStdString(found->note);
            if (!req.contains(QStringLiteral("colour")) && found->colour) req["colour"] = QStringLiteral("#%1").arg(found->colour, 6, 16, QLatin1Char('0'));
            if (!req.contains(QStringLiteral("size")) && found->titleSize > 0) req["size"] = found->titleSize;
        } else if (!req.value(QStringLiteral("ids")).isArray() || req.value(QStringLiteral("ids")).toArray().isEmpty())
            return fail(QStringLiteral("comment takes ids=[...] (names or ids) with title= and text=, or group=<frame> to change one."));
    }
    const auto objectsBefore = m_doc.objects();
    std::vector<dn::ObjectId> before;
    for (const auto& o : objectsBefore) before.push_back(o.id);
    // Card 34E: what the graph's results were before a change, to say after it what changed.
    std::vector<dn::nodes::OutputMeasure> measuredBefore;
    if (changesGraph(op))
        if (NodeEditorWindow* e = nodeEditor(false)) measuredBefore = dn::nodes::measureWatched(e->graph());
    // Card NODEAI (docs/commands/nodes_for_ai.md): an edit answers only the nodes it touched (computed again, an error
    // come or gone, a link or value changed), not the whole graph; full=true (or op=state) gives every node.
    const bool onlyTouched = touchOps().contains(op) && !req.value(QStringLiteral("full")).toBool();
    std::map<NodeId, std::string> printsBefore;
    QStringList levelBefore;
    if (onlyTouched)
        if (NodeEditorWindow* e = nodeEditor(false)) {
            printsBefore = dn::nodes::graphFingerprints(e->graph());
            levelBefore = e->subnetPath();
        }
    // Card NODEOPT: the answer below is written from the graph (the touched nodes' rows), so the editor's own answer
    // need not list every node, value and link first (it did on every call, to be thrown away): answer=brief. The ops
    // whose answer is passed on as it is keep it whole.
    static const QStringList passedOn = {QStringLiteral("close"),      QStringLiteral("physics"),  QStringLiteral("image"),       QStringLiteral("progress"),
                                         QStringLiteral("limits"),     QStringLiteral("profile"),  QStringLiteral("problems"),    QStringLiteral("data"),
                                         QStringLiteral("watch"),      QStringLiteral("tip"),      QStringLiteral("handles"),     QStringLiteral("handledrag"),
                                         QStringLiteral("pickpoints"), QStringLiteral("pickmode"), QStringLiteral("assetparams"), QStringLiteral("find")};
    QJsonObject call = req;
    if (!passedOn.contains(op)) call["answer"] = QStringLiteral("brief");
    const QJsonObject r = nodesControl(call);
    if (!r.value(QStringLiteral("ok")).toBool()) return r;
    if (op == u"close" || op == u"physics") return r;  // card 72D: physics answers the solver's state (residuals, grabs)
    NodeEditorWindow* ed = nodeEditor(false);
    if (!ed) return r;
    const Graph& g = ed->graph();
    QJsonObject o{{"ok", true}};
    if (op == u"add") {
        const NodeId id = NodeId(r.value(QStringLiteral("id")).toVariant().toULongLong());
        o["id"] = qint64(id);
        if (const Node* n = g.node(id)) o["node"] = nodeRow(g, *n, &m_doc);
        o["nodes_in_graph"] = int(g.nodes().size());
        return o;
    }
    if (op == u"bake") {
        std::vector<qint64> made;
        const std::unordered_set<dn::ObjectId> had(before.begin(), before.end());
        for (const auto& x : m_doc.objects())
            if (!had.count(x.id)) made.push_back(qint64(x.id));
        o["baked"] = r.value(QStringLiteral("baked"));
        // Card N-A (docs/commands/node_editor_gh.md): up to 50 ids listed; more as their ranges ("101-1900"), not thousands.
        if (made.size() <= 50) {
            QJsonArray ids;
            for (qint64 x : made) ids.append(x);
            o["new_object_ids"] = ids;
        } else {
            std::sort(made.begin(), made.end());
            QStringList ranges;
            for (size_t i = 0; i < made.size();) {
                size_t j = i;
                while (j + 1 < made.size() && made[j + 1] == made[j] + 1) ++j;
                ranges << (i == j ? QString::number(made[i]) : QStringLiteral("%1-%2").arg(made[i]).arg(made[j]));
                i = j + 1;
            }
            if (ranges.size() > 20) ranges = ranges.mid(0, 20) << QStringLiteral("...");
            o["new_object_count"] = int(made.size());
            o["new_object_ids"] = ranges.join(QStringLiteral(", "));
        }
        o["objects"] = r.value(QStringLiteral("objects"));
        // Batch 28A: how many each output has (node.output: count), which were baked when "out" chose one.
        o["per_output"] = r.value(QStringLiteral("per_output"));
        if (r.contains(QStringLiteral("out"))) o["out"] = r.value(QStringLiteral("out"));
        for (const char* k : {"bake", "replaced", "earlier_bake", "placed", "layer", "preview"})  // card 34E: tied to the graph; 37A: where
            if (r.contains(QLatin1String(k))) o[QLatin1String(k)] = r.value(QLatin1String(k));
        return o;
    }
    if (op == u"image") return r;  // card NODEIMG: the path, size and (PNG) the picture itself
    if (op == u"progress" || op == u"limits" || op == u"profile" || op == u"problems" || op == u"data" || op == u"watch" || op == u"tip" ||
        op == u"handles" ||  // card 44D
        op == u"pickpoints" ||  // card NPICK
        op == u"assetparams")  // card 44F
        return r;
    if (op == u"find") {
        // Card 40J: each found node as state gives it (the compact row), with the subnet it is in.
        QJsonObject out = r;
        out.remove(QStringLiteral("ok"));
        out["ok"] = true;
        QJsonArray rows;
        for (const auto& v : r.value(QStringLiteral("nodes")).toArray()) {
            QJsonObject row = v.toObject();
            std::vector<NodeId> path;
            for (const auto& x : row.value(QStringLiteral("subnet_ids")).toArray()) path.push_back(NodeId(x.toVariant().toULongLong()));
            const auto in = ed->graphAt(path);
            const NodeId id = NodeId(row.value(QStringLiteral("id")).toVariant().toULongLong());
            if (const Node* n = in ? in->node(id) : nullptr) {
                QJsonObject full = nodeRow(*in, *n, &m_doc);
                for (const char* k : {"subnet", "subnet_ids"})
                    if (row.contains(QLatin1String(k))) full[QLatin1String(k)] = row.value(QLatin1String(k));
                if (row.value(QStringLiteral("name")).toString() != full.value(QStringLiteral("name")).toString())
                    full["title"] = row.value(QStringLiteral("name"));  // its own name (a subnet's, a named node's)
                row = full;
            }
            rows.append(row);
        }
        out["nodes"] = rows;
        return out;
    }
    QJsonArray rows;
    // Card NODEAI: only the nodes the edit touched (and the ones it names), when it stayed on the same level.
    const bool sameLevel = onlyTouched && ed->subnetPath() == levelBefore;
    if (sameLevel) {
        const dn::nodes::GraphChanges c = dn::nodes::graphChanges(printsBefore, g);
        std::vector<NodeId> named;
        for (const char* k : {"id", "from", "to"})
            if (r.contains(QLatin1String(k)) || req.contains(QLatin1String(k))) {
                // nodesControl resolved names to ids; read them again the same way.
                const QJsonValue v = req.value(QLatin1String(k));
                const NodeId x = v.isString() ? resolveNodeRef(g, v.toString().toStdString(), nullptr) : NodeId(v.toVariant().toULongLong());
                if (g.node(x)) named.push_back(x);
            }
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) {
            const NodeId x = v.isString() ? resolveNodeRef(g, v.toString().toStdString(), nullptr) : NodeId(v.toVariant().toULongLong());
            if (g.node(x)) named.push_back(x);
        }
        // Card NODEOPT: more than 40 touched nodes (a value changed at the head of a chain of 200): the ones the call
        // names, the ones whose own settings changed, the first with an error or warnings and the ends are listed; the
        // rest are said as a count and their ids (they were one row each: 200 rows for one changed value).
        const dn::nodes::TouchedRows touched = dn::nodes::touchedRows(printsBefore, g, c.changed, named);
        const std::set<NodeId> shown(touched.listed.begin(), touched.listed.end());
        size_t unchanged = 0;
        for (const Node& n : g.nodes()) {
            if (shown.count(n.id)) rows.append(nodeRow(g, n, &m_doc));
            else ++unchanged;
        }
        unchanged -= std::min(unchanged, touched.quiet.size() + touched.troubled.size());
        if (!touched.quiet.empty())
            o["computed_again"] = QStringLiteral("%1 other nodes computed again without errors or warnings, not listed: ids %2 (full=true lists "
                                                 "every node, op=state ids=[...] the ones you name; op=data id= port= reads one result)")
                                      .arg(qulonglong(touched.quiet.size()))
                                      .arg(QString::fromStdString(dn::nodes::idRanges(touched.quiet)));
        if (!touched.troubled.empty())
            o["more_trouble"] = QStringLiteral("%1 more nodes with an error or warnings, or still waiting to be computed, not listed: ids %2 "
                                               "(op=problems lists errors and warnings; op=progress says what is computing)")
                                    .arg(qulonglong(touched.troubled.size()))
                                    .arg(QString::fromStdString(dn::nodes::idRanges(touched.troubled)));
        if (!c.removed.empty()) {
            QJsonArray gone;
            for (NodeId x : c.removed) gone.append(qint64(x));
            o["removed"] = gone;
        }
        o["nodes_in_graph"] = int(g.nodes().size());
        if (unchanged)
            o["unchanged"] = QStringLiteral("%1 other nodes did not change (full=true lists every node, op=state ids=[...] the ones you name)").arg(qulonglong(unchanged));
    } else if ((op == u"state" || op == u"open") && req.value(QStringLiteral("ids")).isArray()) {
        // 2026-12-25 (roadmap 16, item 5): op=state ids=[...]: only these nodes (names or ids).
        std::set<NodeId> wanted;
        QStringList unknown;
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) {
            const NodeId x = v.isString() ? resolveNodeRef(g, v.toString().toStdString(), nullptr) : NodeId(v.toVariant().toULongLong());
            if (g.node(x)) wanted.insert(x);
            else unknown << (v.isString() ? v.toString() : QString::number(v.toVariant().toULongLong()));
        }
        for (const Node& n : g.nodes())
            if (wanted.count(n.id)) rows.append(nodeRow(g, n, &m_doc));
        o["nodes_in_graph"] = int(g.nodes().size());
        if (!unknown.isEmpty()) o["no_such_node"] = QStringLiteral("no node here is called or numbered: %1 (op=find query= finds nodes by name or kind)").arg(unknown.join(QStringLiteral(", ")));
    } else if ((op == u"state" || op == u"open") && !req.value(QStringLiteral("full")).toBool()) {
        // 2026-12-25: a large graph's state is its troubled nodes, its starts and its ends; the others a count, their
        // ids and their kinds (200 nodes were 57 KB, one row each, on every look at the graph).
        const dn::nodes::StateRows st = dn::nodes::stateRows(g);
        const std::set<NodeId> shown(st.listed.begin(), st.listed.end());
        for (const Node& n : g.nodes())
            if (shown.count(n.id)) rows.append(nodeRow(g, n, &m_doc));
        if (!st.rest.empty()) {
            QStringList kinds;
            for (size_t i = 0; i < st.kinds.size() && i < 12; ++i) kinds << QStringLiteral("%1 x %2").arg(qulonglong(st.kinds[i].second)).arg(QString::fromStdString(st.kinds[i].first));
            if (st.kinds.size() > 12) kinds << QStringLiteral("%1 more kinds").arg(qulonglong(st.kinds.size() - 12));
            o["nodes_in_graph"] = int(g.nodes().size());
            o["listed"] = QStringLiteral("%1 of %2 nodes are listed: those with an error, warnings or still to compute (%3 in the graph; op=problems lists all), the "
                                         "starts (no link into them: %4) and the ends (nothing takes their output: %5), at most %6 of each")
                              .arg(rows.size()).arg(qulonglong(g.nodes().size())).arg(qulonglong(st.troubled)).arg(qulonglong(st.starts)).arg(qulonglong(st.ends))
                              .arg(qulonglong(dn::nodes::kStateMost));
            o["not_listed"] = QStringLiteral("%1 other nodes: ids %2; kinds: %3 (op=state ids=[...] lists the ones you name, full=true every node; op=find query= "
                                             "finds nodes by name, kind or value; op=data id= port= reads one result)")
                                  .arg(qulonglong(st.rest.size())).arg(QString::fromStdString(dn::nodes::idRanges(st.rest)), kinds.join(QStringLiteral(", ")));
        }
    } else {
        for (const Node& n : g.nodes()) rows.append(nodeRow(g, n, &m_doc));
    }
    for (const char* k : {"warnings", "replaced", "value_unused"})  // card NODEAI: what the op says about itself
        if (r.contains(QLatin1String(k))) o[QLatin1String(k)] = r.value(QLatin1String(k));
    if (r.contains(QStringLiteral("reference"))) o["reference"] = r.value(QStringLiteral("reference"));  // card 37A
    o["nodes"] = rows;
    if (!sameLevel && !g.groups().empty()) {
        QJsonArray groups;
        for (const Group& gr : g.groups()) {
            QJsonArray m;
            for (NodeId x : gr.members) m.append(qint64(x));
            QJsonObject x{{"id", gr.id}, {"name", QString::fromStdString(gr.name)}, {"members", m}};
            if (!gr.note.empty()) x["note"] = QString::fromStdString(gr.note);  // card 40E: a comment frame's text
            groups.append(x);
        }
        o["groups"] = groups;
    }
    if (r.value(QStringLiteral("computing")).toBool()) o["computing"] = true;
    if (const auto loops = dn::nodes::loopLines(g); !loops.empty()) o["loops"] = textArray(loops);  // card 72B: rounds, why it stopped
    if (r.contains(QStringLiteral("still_computing"))) o["still_computing"] = r.value(QStringLiteral("still_computing"));  // card N-A
    if (r.contains(QStringLiteral("subnet"))) o["subnet"] = r.value(QStringLiteral("subnet"));  // card 34E: subnets through MCP
    if (r.contains(QStringLiteral("added"))) o["added"] = r.value(QStringLiteral("added"));
    for (const char* k : {"key", "version", "parameters", "updated", "reroute", "reroutes", "dissolved"})  // card 44F
        if (r.contains(QLatin1String(k))) o[QLatin1String(k)] = r.value(QLatin1String(k));
    if (op == u"comment" && r.contains(QStringLiteral("group"))) o["frame"] = r.value(QStringLiteral("group"));  // card 40E
    // Card 34E: what the change did to the results (counts, sizes, extent), before -> after.
    if (changesGraph(op) && !r.value(QStringLiteral("computing")).toBool()) {
        const auto after = dn::nodes::measureWatched(g);
        if (!after.empty() || !measuredBefore.empty()) {
            std::vector<std::string> lines = dn::nodes::changeLines(measuredBefore, after, &g);  // card 44F: &g
            // Card NODEAI: an edit's answer leaves out the watched results it did not change ("6.Points: unchanged ...").
            if (sameLevel) {
                const auto kept = std::remove_if(lines.begin(), lines.end(), [](const std::string& l) {
                    const size_t colon = l.find(": unchanged");
                    return colon != std::string::npos && l.find(' ') > colon;  // "<id>.<output>: unchanged ..."
                });
                const size_t dropped = size_t(lines.end() - kept);
                lines.erase(kept, lines.end());
                if (dropped) lines.push_back(std::to_string(dropped) + " other watched results unchanged");
            }
            o["changes"] = textArray(lines);
        }
    }
    const QJsonArray sel = r.value(QStringLiteral("selected")).toArray();
    if (!sel.isEmpty()) o["selected"] = sel;
    // Card 40L: which results the viewports draw (Selected Only on: only the selected nodes'), and how many nodes' they are.
    if (op == u"preview" || r.value(QStringLiteral("preview_mode")).toString() == u"selected") {
        o["preview_mode"] = r.value(QStringLiteral("preview_mode"));
        o["previewed"] = r.value(QStringLiteral("previewed"));
    }
    if (r.value(QStringLiteral("depth")).toInt() > 0) o["path"] = r.value(QStringLiteral("path"));
    return o;
}

// Card 34E (docs/commands/ai_freeform.md): op=build (a graph, or changes to one, as data: one undo step), op=template
// (a common pattern with parameters), op=params (named sliders set). Tried on a copy first: a mistake changes nothing and
// says which entry. The answer gives the nodes' names and ids, what changed in the watched results, and with bake=true
// bakes (replace=true takes the last bake of the same nodes out).
QJsonObject MainWindow::mcpNodesBuild(const QJsonObject& req, const QString& op)
{
    struct CodeAllowedOnce {  // card 58F: the gate's yes is for this build only
        ~CodeAllowedOnce() { s_buildCodeAllowed = false; }
    } once;
    using namespace dn::nodes;
    namespace json = dn::json;
    NodeEditorWindow* ed = nodeEditor(true);
    if (ed->viewReadOnly()) return fail(QStringLiteral("The editor shows the inside of a saved node (read only): nodes op=exit first."));
    Graph& g = ed->graph();
    json::Value spec;
    const GraphTemplate* tpl = nullptr;
    if (op == u"build") {
        QJsonObject b;
        for (const char* k : {"nodes", "links", "disconnect", "remove", "clear"})
            if (req.contains(QLatin1String(k))) b[QLatin1String(k)] = req.value(QLatin1String(k));
        if (b.isEmpty()) return fail(QStringLiteral("build takes nodes (a list of {name, kind, set ...}), links, disconnect, remove, clear, frames; see describe_tool nodes."));
        const auto v = coreJson(b);
        if (!v) return fail(QStringLiteral("build: the request could not be read."));
        spec = *v;
    } else if (op == u"template") {
        const QString name = req.value(QStringLiteral("name")).toString();
        tpl = findGraphTemplate(name.toStdString());
        if (!tpl) {
            QStringList names;
            for (const auto& t : graphTemplates()) names << QString::fromStdString(t.name);
            return fail(QStringLiteral("No template \"%1\" (templates: %2; nodes op=templates lists them with their parameters).").arg(name, names.join(QStringLiteral(", "))));
        }
        std::optional<json::Value> params;
        if (req.contains(QStringLiteral("params"))) params = coreJson(req.value(QStringLiteral("params")));
        std::string why;
        const auto r = templateRequest(*tpl, params ? &*params : nullptr, &why);
        if (!r) return fail(QString::fromStdString(why));
        spec = *r;
        if (req.value(QStringLiteral("clear")).toBool()) spec.set("clear", json::Value::boolean(true));
    }
    std::optional<json::Value> values;
    if (op == u"params") {
        if (!req.value(QStringLiteral("values")).isObject()) return fail(QStringLiteral("params takes values: {\"name\": number, ...} (the graph's named sliders)."));
        values = coreJson(req.value(QStringLiteral("values")));
    }
    BuildOptions opts;
    // As op=add asks: a command node of a file command writes files (Full and the user's yes, through op=add); a script
    // node's code is Python (Full and the user's yes, through op=script).
    opts.allowKind = [this](const NodeKind& k) {
        if (!k.command.empty() && isFileCommand(QString::fromStdString(k.command)))
            return std::string("a ") + k.command + " node works with files: add it with op=add (it asks the user)";
        if (k.key == "attr.python")  // card 43B: its Code is Python
            return std::string("Element Python runs Python: add it with op=add, then give its Code with op=set (Full permission; it asks the user). "
                               "Element Code (attr.code) does the same jobs without Python and may come in build");
        return std::string();
    };
    opts.allowProp = [](const Node& n, const std::string& key) {
        if (isJsScriptNode(n)) return std::string();  // card 38A: JavaScript is sandboxed: its code and ports may come in build
        if (key == "script.inputs" || key == "script.outputs") return std::string();  // card 39D: ports alone, as op=script without code
        if (s_buildCodeAllowed && key.rfind("script.", 0) == 0) return std::string();  // card 58F: the user allowed this build's code
        return key.rfind("script.", 0) == 0 ? std::string("a script node's code is given with op=script (it asks the user)") : std::string();
    };
    opts.prefix = req.value(QStringLiteral("prefix")).toString().toStdString();
    opts.objectRefs = [this](const std::vector<long long>& ids, std::string& why) {  // card 37A: "refs": {"object_ids": [...]}
        std::vector<dn::ObjectId> found;
        std::string unknown;
        for (long long x : ids) {
            if (m_doc.find(dn::ObjectId(x))) found.push_back(dn::ObjectId(x));
            else unknown += (unknown.empty() ? "" : ", ") + std::to_string(x);
        }
        if (!unknown.empty()) why = "no object " + unknown + " in the model (get_scene lists the ids)";
        return dn::nodes::uuidsOf(m_doc, found);
    };
    double right = 0;
    bool any = false;
    if (!spec.flag("clear"))
        for (const Node& n : g.nodes()) right = any ? std::max(right, n.x) : n.x, any = true;
    opts.x = any ? right + 320 : 0;
    // Card 40E: comment frames in the same request: frames=[{"title", "text", "nodes": [names or ids], "colour"}], made
    // after the nodes, in the same undo step; a frame naming a node that is not there fails the whole request.
    struct FrameSpec {
        std::string title, text;
        std::vector<std::string> nodes;
        unsigned colour = 0;
    };
    std::vector<FrameSpec> frames;
    if (op == u"build" && req.contains(QStringLiteral("frames"))) {
        QJsonArray list = req.value(QStringLiteral("frames")).isArray() ? req.value(QStringLiteral("frames")).toArray() : QJsonArray{req.value(QStringLiteral("frames"))};
        for (qsizetype i = 0; i < list.size(); ++i) {
            const QJsonObject f = list[i].toObject();
            const QString at = QStringLiteral("frames[%1]").arg(i);
            if (f.isEmpty()) return fail(QStringLiteral("Nothing was changed: %1 is {\"title\", \"text\", \"nodes\": [names], \"colour\": \"#rrggbb\"}.").arg(at));
            for (auto it = f.begin(); it != f.end(); ++it)
                if (!QStringList{QStringLiteral("title"), QStringLiteral("text"), QStringLiteral("nodes"), QStringLiteral("colour"), QStringLiteral("color")}.contains(it.key()))
                    return fail(QStringLiteral("Nothing was changed: %1: unknown key \"%2\" (title, text, nodes, colour).").arg(at, it.key()));
            FrameSpec x;
            x.title = f.value(QStringLiteral("title")).toString(QStringLiteral("Comment")).toStdString();
            x.text = f.value(QStringLiteral("text")).toString().toStdString();
            const QString hex = f.value(QStringLiteral("colour")).toString(f.value(QStringLiteral("color")).toString());
            if (!hex.isEmpty()) {
                bool okHex = false;
                x.colour = hex.startsWith(u'#') ? hex.mid(1).toUInt(&okHex, 16) : 0u;
                if (!okHex || hex.size() != 7) return fail(QStringLiteral("Nothing was changed: %1: colour is #rrggbb, not %2.").arg(at, hex));
            }
            for (const auto& n : f.value(QStringLiteral("nodes")).toArray())
                x.nodes.push_back(n.isString() ? n.toString().toStdString() : std::to_string(n.toVariant().toLongLong()));
            if (x.nodes.empty()) return fail(QStringLiteral("Nothing was changed: %1 has no nodes (the names given in this request, or ids).").arg(at));
            frames.push_back(std::move(x));
        }
    }
    // Card NODEGAP2 (1-9, gap 15): steps packed into subnets in the same request: subnets=[{"name": "Ratio", "nodes":
    // [names or ids]}], packed after the nodes are made and before the frames (a frame names a subnet by its name), in
    // the same undo step.
    std::vector<FrameSpec> subnets;  // title = the subnet's name
    if (op == u"build" && req.contains(QStringLiteral("subnets"))) {
        const QJsonArray list = req.value(QStringLiteral("subnets")).toArray();
        for (qsizetype i = 0; i < list.size(); ++i) {
            const QJsonObject f = list[i].toObject();
            const QString at = QStringLiteral("subnets[%1]").arg(i);
            for (auto it = f.begin(); it != f.end(); ++it)
                if (!QStringList{QStringLiteral("name"), QStringLiteral("nodes")}.contains(it.key()))
                    return fail(QStringLiteral("Nothing was changed: %1: unknown key \"%2\" (name, nodes).").arg(at, it.key()));
            FrameSpec x;
            x.title = f.value(QStringLiteral("name")).toString(QStringLiteral("Subnet")).toStdString();
            for (const auto& n : f.value(QStringLiteral("nodes")).toArray())
                x.nodes.push_back(n.isString() ? n.toString().toStdString() : std::to_string(n.toVariant().toLongLong()));
            if (x.nodes.empty()) return fail(QStringLiteral("Nothing was changed: %1 has no nodes (the names given in this request, or ids).").arg(at));
            subnets.push_back(std::move(x));
        }
    }
    auto frameMembers = [&](const Graph& in, const FrameSpec& f, std::string* why) {
        std::vector<NodeId> ids;
        for (const std::string& ref : f.nodes) {
            std::string w;
            const NodeId id = findNamedNode(in, opts.prefix + ref, &w);
            const NodeId plain = id ? id : findNamedNode(in, ref, &w);
            if (!plain) {
                *why = "frame \"" + f.title + "\": no node \"" + ref + "\"" + (w.empty() ? std::string() : " (" + w + ")");
                return std::vector<NodeId>{};
            }
            ids.push_back(plain);
        }
        return ids;
    };
    // Tried on a copy first.
    BuildResult trial;
    {
        Graph copy = g;
        trial = values ? setParams(copy, *values) : buildGraph(copy, spec, opts);
        for (const FrameSpec& f : subnets) {  // card NODEGAP2: before the frames, which may name a subnet
            if (!trial.ok) break;
            std::string why;
            const auto ids = frameMembers(copy, f, &why);
            if (ids.empty() || !dn::nodes::makeSubnet(copy, ids, f.title, &why))
                trial.ok = false, trial.error = "subnet \"" + f.title + "\": " + (why.empty() ? std::string("could not be made") : why);
        }
        for (const FrameSpec& f : frames) {
            if (!trial.ok) break;
            std::string why;
            if (frameMembers(copy, f, &why).empty()) trial.ok = false, trial.error = why;
        }
    }
    if (!trial.ok) return fail(QStringLiteral("Nothing was changed: %1").arg(QString::fromStdString(trial.error)));
    const auto measuredBefore = measureWatched(g);
    BuildResult done;
    const QString label = op == u"params" ? qtr("Set Parameters") : op == u"template" ? qtr("Template %1", QString::fromStdString(tpl->name)) : qtr("Build");
    std::vector<int> madeFrames;
    std::vector<NodeId> madeSubnets;
    ed->edit(label, [&] {
        done = values ? setParams(g, *values) : buildGraph(g, spec, opts);
        // Card 46A: values a node lists in props "metres" are metres, in the model's units here.
        if (done.ok) convertMetreValues(g, ON::UnitScale(ON::LengthUnitSystem::Meters, m_doc.units()));
        for (const FrameSpec& f : subnets) {  // card NODEGAP2
            std::string why;
            const auto ids = done.ok ? frameMembers(g, f, &why) : std::vector<NodeId>{};
            if (const NodeId made = ids.empty() ? 0 : dn::nodes::makeSubnet(g, ids, f.title, &why)) madeSubnets.push_back(made);
        }
        for (const FrameSpec& f : frames) {  // card 40E
            std::string why;
            const auto ids = done.ok ? frameMembers(g, f, &why) : std::vector<NodeId>{};
            if (ids.empty()) continue;
            const int gid = g.addGroup(f.title, ids);
            if (gid) g.setGroupLook(gid, f.title, f.text, f.colour, 0);
            if (gid) madeFrames.push_back(gid);
        }
    });
    // Card 58F: with frames, what was made is tidied with its frames apart (they lay over each other), in the build's step.
    if (done.ok && !madeFrames.empty() && !done.added.empty() && ed->canvas())
        ed->canvas()->arrange(NodeCanvas::Arrange::Tidy, std::vector<NodeId>(done.added.begin(), done.added.end()), false);
    QJsonObject stateReq{{"op", "state"}, {"answer", "brief"}};  // card NODEOPT: only whether it still computes is read
    if (req.contains(QStringLiteral("wait_s"))) stateReq["wait_s"] = req.value(QStringLiteral("wait_s"));
    const QJsonObject st = nodesControl(stateReq);  // waits for the compute
    const Graph& now = ed->graph();
    QJsonObject o{{"ok", done.ok}};
    if (!done.ok) o["error"] = QString::fromStdString(done.error);
    QJsonObject names;
    for (const auto& [n, id] : done.names) names[QString::fromStdString(n)] = qint64(id);
    if (!names.isEmpty()) o["names"] = names;
    if (op != u"params") {
        o["added"] = int(done.added.size());
        if (done.links) o["links"] = done.links;
        if (!done.removed.empty()) o["removed"] = int(done.removed.size());
    }
    if (!done.notes.empty()) o["notes"] = textArray(done.notes);
    if (!madeFrames.empty()) {  // card 40E
        QJsonArray fr;
        for (int x : madeFrames) fr.append(x);
        o["frames"] = fr;
    }
    if (!madeSubnets.empty()) {  // card NODEGAP2
        QJsonArray sn;
        for (NodeId x : madeSubnets) sn.append(qint64(x));
        o["subnets"] = sn;
    }
    if (st.value(QStringLiteral("computing")).toBool()) {
        o["computing"] = true;
        o["still_computing"] = st.value(QStringLiteral("still_computing"));
    } else {
        o["changes"] = textArray(changeLines(measuredBefore, measureWatched(now), &now));  // card 44F: &now
    }
    // The nodes this request made or changed, and any node with an error or a warning (op=state full=true lists every node).
    std::set<NodeId> shown(done.added.begin(), done.added.end());
    if (op != u"template") shown.insert(done.edited.begin(), done.edited.end());
    std::vector<NodeId> toList;
    for (const Node& n : now.nodes()) {
        const NodeState* s = now.state(n.id);
        const bool trouble = s && (!s->error.empty() || !s->warnings.empty());
        if (trouble || (op != u"template" && shown.count(n.id))) toList.push_back(n.id);
    }
    // Card NODEOPT: a request that made more than 40 nodes (a chain of 200): the first with an error or warnings and the
    // ends are listed; the rest are in `names` and said as a count and their ids (they were one row each).
    const dn::nodes::TouchedRows listed =
        dn::nodes::touchedRows(toList.size() > dn::nodes::kTouchedAllUpTo ? dn::nodes::graphFingerprints(now) : std::map<NodeId, std::string>{}, now,
                               toList, {});
    QJsonArray rows;
    for (NodeId id : listed.listed)
        if (const Node* n = now.node(id)) rows.append(nodeRow(now, *n, &m_doc));
    if (!listed.quiet.empty())
        o["not_listed"] = QStringLiteral("%1 other nodes made or changed without errors or warnings, not listed: ids %2 (names has their "
                                         "names; op=state ids=[...] lists the ones you name)")
                              .arg(qulonglong(listed.quiet.size()))
                              .arg(QString::fromStdString(dn::nodes::idRanges(listed.quiet)));
    if (!listed.troubled.empty())
        o["more_trouble"] = QStringLiteral("%1 more nodes with an error or warnings, or still waiting to be computed, not listed: ids %2 "
                                           "(op=problems lists errors and warnings; op=progress says what is computing)")
                                .arg(qulonglong(listed.troubled.size()))
                                .arg(QString::fromStdString(dn::nodes::idRanges(listed.troubled)));
    if (op == u"template") {
        o["template"] = QString::fromStdString(tpl->name);
        QStringList ps;
        for (const auto& p : tpl->params) ps << QString::fromStdString(p.name);
        o["params"] = QStringLiteral("%1 (sliders of those names; change them with op=params values={...})").arg(ps.join(QStringLiteral(", ")));
        if (!tpl->tryChange.empty()) o["try"] = QString::fromStdString(tpl->tryChange);
    }
    o["nodes_in_graph"] = int(now.nodes().size());
    if (const auto loops = dn::nodes::loopLines(now); !loops.empty()) o["loops"] = textArray(loops);  // card 72B: rounds, why it stopped
    // bake=true: the nodes marked to bake (a template's), else the watched ones; or a list of names / ids.
    const QJsonValue bakeArg = req.value(QStringLiteral("bake"));
    if (done.ok && !st.value(QStringLiteral("computing")).toBool() && (bakeArg.isArray() || bakeArg.toBool())) {
        QJsonArray ids;
        if (bakeArg.isArray()) {
            for (const auto& x : bakeArg.toArray()) {
                std::string why;
                const NodeId id = findNamedNode(now, x.isString() ? x.toString().toStdString() : std::to_string(x.toVariant().toLongLong()), &why);
                if (!id) return fail(QStringLiteral("bake: %1").arg(why.empty() ? QStringLiteral("no node %1").arg(x.toVariant().toString()) : QString::fromStdString(why)));
                ids.append(qint64(id));
            }
        } else {
            for (const Node& n : now.nodes())
                if (n.prop("bake") == "yes") ids.append(qint64(n.id));
            if (ids.isEmpty()) {
                std::set<NodeId> watched;
                for (const auto& [id, port] : watchedOutputs(now)) watched.insert(id);
                for (NodeId id : watched) ids.append(qint64(id));
            }
        }
        QJsonObject b{{"op", "bake"}, {"ids", ids}, {"replace", req.value(QStringLiteral("replace")).toBool(false)}};
        if (req.contains(QStringLiteral("out"))) b["out"] = req.value(QStringLiteral("out"));
        for (const char* k : {"offset", "at", "layer", "color", "colour"})  // card 37A: where the bake goes; 38B: layer, colour
            if (req.contains(QLatin1String(k))) b[QLatin1String(k)] = req.value(QLatin1String(k));
        const size_t had = m_doc.objects().size();
        const QJsonObject br = nodesControl(b);
        if (!br.value(QStringLiteral("ok")).toBool()) o["bake_error"] = br.value(QStringLiteral("error"));
        else {
            QJsonObject baked{{"objects_added", br.value(QStringLiteral("baked"))}, {"objects_in_model", int(m_doc.objects().size())}};
            for (const char* k : {"bake", "replaced", "earlier_bake", "placed", "layer", "preview"})
                if (br.contains(QLatin1String(k))) baked[QLatin1String(k)] = br.value(QLatin1String(k));
            (void)had;
            o["baked"] = baked;
        }
    }
    o["nodes"] = rows;  // always there: the answer is read as lines (its fields, then the rows)
    return o;
}
