// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 22, node player card (docs/commands/nodes.md, 第二步): the side panel's rows for a script node (its inputs and
// outputs, the code box, Run, Run on change, Save as Node Kind) and NodePlayer's switches on the nodes it can ask for.
#include "NodeExtras.h"

#include <QAction>
#include <QApplication>
#include <QMessageBox>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <filesystem>
#include <map>
#include <set>

#include "CodeEditor.h"
#include "Language.h"
#include "NodeEditor.h"
#include "NodeLibrary.h"
#include "NodePhysicsUi.h"
#include "core/nodes/Player.h"
#include "core/nodes/ScriptNode.h"
#include "core/nodes/NativePacks.h"

using namespace dn::nodes;

namespace {

std::function<void(const QString&)>& commandRunner()
{
    static std::function<void(const QString&)> f;
    return f;
}

// The code box being typed in survives the panel being built again after each change (its text is the node's now):
// where the cursor was and whether it had the keyboard.
struct CodeBoxState {
    int cursor = 0, scroll = 0;
    bool focused = false;
};
std::map<NodeId, CodeBoxState>& codeBoxes()
{
    static std::map<NodeId, CodeBoxState> m;
    return m;
}

const std::vector<Type>& portTypes()
{
    static const std::vector<Type> t = {Type::Any, Type::Number, Type::Integer, Type::Boolean, Type::Text,
                                        Type::Point, Type::Vector, Type::Plane, Type::Geometry};
    return t;
}

// One port's row: name, type, (List for an input), remove.
QWidget* portRow(QWidget* parent, const ScriptPort& p, bool input, const std::function<void(ScriptPort)>& changed,
                 const std::function<void()>& removed)
{
    auto* row = new QWidget(parent);
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    auto* name = new QLineEdit(QString::fromStdString(p.name), row);
    name->setObjectName(QStringLiteral("portName"));
    name->setToolTip(qtr("A Python name: letters, digits and _, not starting with a digit."));
    auto* type = new QComboBox(row);
    type->setObjectName(QStringLiteral("portType"));
    for (Type t : portTypes()) type->addItem(NodeEditorWindow::nodeWord(typeName(t)), int(t));
    type->setCurrentIndex(type->findData(int(p.type)));
    h->addWidget(name, 1);
    h->addWidget(type);
    QCheckBox* list = nullptr;
    if (input) {
        list = new QCheckBox(qtr("List"), row);
        list->setChecked(p.list);
        list->setToolTip(qtr("On: the whole list comes in as a Python list, run once. Off: one item per run."));
        h->addWidget(list);
    }
    auto* remove = new QToolButton(row);
    remove->setText(QStringLiteral("−"));
    remove->setToolTip(input ? qtr("Remove this input") : qtr("Remove this output"));
    h->addWidget(remove);
    auto now = [name, type, list] {
        ScriptPort q;
        q.name = name->text().trimmed().toStdString();
        q.type = Type(type->currentData().toInt());
        q.list = list && list->isChecked();
        return q;
    };
    QObject::connect(name, &QLineEdit::editingFinished, row, [now, changed, p] {
        if (now() != p) changed(now());
    });
    QObject::connect(type, &QComboBox::activated, row, [now, changed] { changed(now()); });
    if (list) QObject::connect(list, &QCheckBox::toggled, row, [now, changed] { changed(now()); });
    QObject::connect(remove, &QToolButton::clicked, row, [removed] { removed(); });
    return row;
}

QString freeName(const ScriptSpec& s, const char* stem)
{
    for (int i = 0;; ++i) {
        const std::string n = i == 0 ? std::string(stem) : std::string(stem) + std::to_string(i);
        bool used = false;
        for (const auto* list : {&s.inputs, &s.outputs})
            for (const ScriptPort& p : *list) used = used || p.name == n;
        if (!used) return QString::fromStdString(n);
    }
}

void addScriptRows(NodeEditorWindow* editor, NodeId id, QVBoxLayout* v, QWidget* body)
{
    const Node* n = editor->graph().node(id);
    const ScriptSpec spec = scriptSpecOf(*n);
    // Every change of ports or code goes through here: one undo step, recomputed.
    auto apply = [editor, id](const QString& what, const ScriptSpec& s) {
        std::string why;
        Graph trial = editor->graph();
        if (!setScriptSpec(trial, id, s, &why)) {
            editor->say(QString::fromStdString(why));
            return false;
        }
        editor->edit(what, [&] { setScriptSpec(editor->graph(), id, s); });
        return true;
    };
    auto section = [body, v](const QString& title) {
        auto* l = new QLabel(QStringLiteral("<b>%1</b>").arg(title.toHtmlEscaped()), body);
        v->addWidget(l);
    };
    for (int pass = 0; pass < 2; ++pass) {
        const bool input = pass == 0;
        section(input ? qtr("Script inputs") : qtr("Script outputs"));
        const std::vector<ScriptPort>& ports = input ? spec.inputs : spec.outputs;
        for (size_t i = 0; i < ports.size(); ++i) {
            v->addWidget(portRow(
                body, ports[i], input,
                [apply, spec, input, i](ScriptPort q) {
                    ScriptSpec s = spec;
                    (input ? s.inputs : s.outputs)[i] = q;
                    apply(qtr("Script Ports"), s);
                },
                [apply, spec, input, i] {
                    ScriptSpec s = spec;
                    auto& l = input ? s.inputs : s.outputs;
                    l.erase(l.begin() + long(i));
                    apply(qtr("Script Ports"), s);
                }));
        }
        auto* add = new QPushButton(input ? qtr("Add Input") : qtr("Add Output"), body);
        add->setObjectName(input ? QStringLiteral("addInput") : QStringLiteral("addOutput"));
        QObject::connect(add, &QPushButton::clicked, body, [apply, spec, input] {
            ScriptSpec s = spec;
            const QString name = freeName(s, input ? "x" : "a");
            (input ? s.inputs : s.outputs).push_back({name.toStdString(), Type::Any, false});
            apply(qtr("Script Ports"), s);
        });
        v->addWidget(add, 0, Qt::AlignLeft);
    }

    section(spec.js ? qtr("JavaScript code") : qtr("Python code"));  // card 38A
    auto* code = new CodeEditor(body, spec.js ? CodeEditor::Language::JavaScript : CodeEditor::Language::Python);
    code->setPlainText(QString::fromStdString(spec.code));
    code->setObjectName(QStringLiteral("scriptCode"));
    code->setMinimumHeight(260);
    if (const NodeState* st = editor->graph().state(id); st && !st->error.empty())
        code->setErrorLine(CodeEditor::lineOfError(QString::fromStdString(st->error)), QString::fromStdString(st->error));
    code->setPlaceholderText(spec.js ? qtr("JavaScript: the inputs are variables (geometry as {id, kind} for dn.surfaceAt, dn.closestPoint ...); assign the outputs, declared already.")
                                     : qtr("Python: the inputs are variables; set the outputs by name."));
    v->addWidget(code);
    // Back where it was before the panel was built again.
    if (const auto it = codeBoxes().find(id); it != codeBoxes().end()) {
        QTextCursor c = code->textCursor();
        c.setPosition(std::min(it->second.cursor, int(code->toPlainText().size())));
        code->setTextCursor(c);
        code->verticalScrollBar()->setValue(it->second.scroll);
        if (it->second.focused) QTimer::singleShot(0, code, [code] { code->setFocus(); });
    }
    auto remember = [code, id](bool focused) {
        codeBoxes()[id] = {code->textCursor().position(), code->verticalScrollBar()->value(), focused};
    };
    auto runCode = [apply, spec, code, remember] {
        const std::string text = code->toPlainText().toStdString();
        remember(code->hasFocus());
        if (text == spec.code) return;
        ScriptSpec s = spec;
        s.code = text;
        apply(qtr("Edit Script"), s);
    };
    auto* row = new QWidget(body);
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    auto* run = new QPushButton(qtr("Run"), row);
    run->setObjectName(QStringLiteral("runScript"));
    run->setToolTip(qtr("Run the code now (Cmd+Return in the code box)."));
    auto* onChange = new QCheckBox(qtr("Run on change"), row);
    onChange->setObjectName(QStringLiteral("runOnChange"));
    onChange->setToolTip(qtr("Run the code a moment after you stop typing."));
    onChange->setChecked(QSettings().value(QStringLiteral("nodeEditor/scriptRunOnChange"), true).toBool());
    auto* big = new QPushButton(qtr("Edit in Window"), row);
    big->setObjectName(QStringLiteral("scriptWindow"));
    big->setToolTip(qtr("The code in a large editor window of its own (also: double-click the node)."));
    QObject::connect(big, &QPushButton::clicked, row, [editor, id] { openScriptWindow(editor, id); });
    h->addWidget(run);
    h->addWidget(onChange);
    h->addStretch();
    h->addWidget(big);
    v->addWidget(row);
    auto* timer = new QTimer(code);
    timer->setSingleShot(true);
    timer->setInterval(700);
    QObject::connect(timer, &QTimer::timeout, code, runCode);
    QObject::connect(run, &QPushButton::clicked, code, runCode);
    QObject::connect(onChange, &QCheckBox::toggled, code, [](bool on) { QSettings().setValue(QStringLiteral("nodeEditor/scriptRunOnChange"), on); });
    QObject::connect(code, &QPlainTextEdit::textChanged, code, [timer, onChange, code, remember] {
        remember(code->hasFocus());
        if (onChange->isChecked()) timer->start();
    });
    QObject::connect(code, &QPlainTextEdit::cursorPositionChanged, code, [remember, code] { remember(code->hasFocus()); });
    auto* shortcut = new QAction(code);
    shortcut->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return));
    shortcut->setShortcutContext(Qt::WidgetShortcut);
    code->addAction(shortcut);
    QObject::connect(shortcut, &QAction::triggered, code, runCode);

    auto* save = new QPushButton(qtr("Save as Node Kind..."), body);
    save->setObjectName(QStringLiteral("saveNodeKind"));
    save->setToolTip(qtr("Keep this script as a node of its own in the library (My Nodes), in the user nodes folder."));
    QObject::connect(save, &QPushButton::clicked, body, [editor, id, code] {
        const Node* node = editor->graph().node(id);
        if (!node) return;
        ScriptSpec s = scriptSpecOf(*node);
        s.code = code->toPlainText().toStdString();
        bool ok = false;
        const QString name = QInputDialog::getText(editor, qtr("Save as Node Kind"), qtr("Name of the node:"), QLineEdit::Normal,
                                                   QString::fromStdString(node->prop("name")), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        const QString desc = QInputDialog::getText(editor, qtr("Save as Node Kind"), qtr("What it does, in a line:"), QLineEdit::Normal, QString(), &ok);
        if (!ok) return;
        s.name = name.toStdString();
        s.description = desc.trimmed().toStdString();
        std::string why;
        const std::string path = saveKindFile(userNodesFolder().toStdString(), s, &why);
        if (path.empty()) {
            editor->say(QString::fromStdString(why));
            return;
        }
        reloadNodePacks();
        if (editor->library()) editor->library()->refresh();
        editor->say(qtr("Saved as the node kind %1 (%2); it is in the library under My Nodes.", name, QString::fromStdString(path)));
    });
    v->addWidget(save, 0, Qt::AlignLeft);
}

void addPlayerRows(NodeEditorWindow* editor, NodeId id, QVBoxLayout* v, QWidget* body)
{
    const Node* n = editor->graph().node(id);
    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    v->addLayout(form);
    auto setProp = [editor, id](const QString& what, const char* key, const std::string& value) {
        editor->edit(what, [&] { editor->graph().setProp(id, key, value, false); });
    };
    if (playerAskable(n->kind)) {
        auto* ask = new QCheckBox(qtr("Ask in NodePlayer"), body);
        ask->setObjectName(QStringLiteral("playerAsk"));
        ask->setChecked(playerAsks(*n));
        ask->setToolTip(qtr("NodePlayer asks for this value on the command line before it computes."));
        const bool byDefault = n->kind == "slider" || n->kind == "model.pick";
        QObject::connect(ask, &QCheckBox::toggled, body, [setProp, byDefault](bool on) {
            setProp(qtr("Ask in NodePlayer"), "player.ask", on == byDefault ? std::string() : (on ? "1" : "0"));
        });
        form->addRow(ask);
        auto* name = new QLineEdit(QString::fromStdString(n->prop("name")), body);
        name->setObjectName(QStringLiteral("playerName"));
        name->setPlaceholderText(QString::fromStdString(playerName(editor->graph(), *n)));
        name->setToolTip(qtr("What NodePlayer calls it on the command line."));
        QObject::connect(name, &QLineEdit::editingFinished, body, [editor, id, name, setProp] {
            const Node* x = editor->graph().node(id);
            const std::string t = name->text().trimmed().toStdString();
            if (x && x->prop("name") != t) setProp(qtr("Rename"), "name", t);
        });
        form->addRow(qtr("Name"), name);
    } else if (n->kind != "model.pick") {
        auto* bake = new QCheckBox(qtr("Add in NodePlayer"), body);
        bake->setObjectName(QStringLiteral("playerBake"));
        bake->setChecked(playerBakes(*n));
        bake->setToolTip(qtr("NodePlayer adds the results of the nodes marked so; when none is marked, the ends of the graph."));
        QObject::connect(bake, &QCheckBox::toggled, body, [setProp](bool on) { setProp(qtr("Add in NodePlayer"), "player.bake", on ? "1" : ""); });
        form->addRow(bake);
    }
}

}  // namespace

QString userNodesFolder()
{
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    const QString base = !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(base).filePath(QStringLiteral("nodes"));
}

namespace {

// Card 40D (docs/commands/nodes.md, 原生节点包): the built-in packs folder inside the app, the trust question for a
// native pack the person put in the nodes folder (once per file content: a yes is remembered by its SHA-256, a no for
// this session), log lines, and closing the libraries when the app quits.
void installNativePackSupport()
{
    static bool done = false;
    if (done) return;
    done = true;
    std::vector<std::string> folders;
    const QDir app(QCoreApplication::applicationDirPath());
    for (const QString& f : {app.filePath(QStringLiteral("nodepacks")), app.filePath(QStringLiteral("../PlugIns/nodepacks")), app.filePath(QStringLiteral("../../../nodepacks"))})
        if (QDir(f).exists()) {  // the second: a build tree's, when the bundle has none
            folders.push_back(QDir(f).canonicalPath().toStdString());
            break;
        }
    setBuiltInNativePackFolders(folders);
    setNativePackLog([](const std::string& line) { qWarning("Native node pack: %s", line.c_str()); });
    // Not asked while the packs are being read (that may be at start, before the window is up): the library stays out,
    // and the question comes once the event loop runs; a yes reads the packs again.
    setNativePackTrust([](const std::string& path, const std::string& hash) {
        static std::set<std::string> refused, asking;  // this session
        const QString key = QStringLiteral("nodes/trustedNative/") + QString::fromStdString(hash);
        if (QSettings().value(key).toBool()) return true;
        if (refused.count(hash) || asking.count(hash)) return false;
        const QString platform = QGuiApplication::platformName();
        if (!qobject_cast<QApplication*>(QCoreApplication::instance()) || platform == u"offscreen" || platform == u"minimal") return false;
        asking.insert(hash);
        QTimer::singleShot(0, qApp, [path, hash, key] {
            // Not exec(): no nested event loop (the packs may be read again, or the app quit, while it is open).
            auto* box = new QMessageBox(QMessageBox::Warning, qtr("Load Native Node Pack?"),
                                        qtr("%1 is a native node pack. Loading it runs its own code with everything Sophicfire may do: read and change "
                                            "your files, use the network. Load it only if you trust where it came from.",
                                            QString::fromStdString(std::filesystem::path(path).filename().string())),
                                        QMessageBox::NoButton, QApplication::activeWindow());
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->setObjectName(QStringLiteral("nativePackTrust"));
            box->setInformativeText(qtr("File: %1\nSHA-256: %2\n\nThe answer Yes is remembered for this exact file; a changed file is asked about again.",
                                        QString::fromStdString(path), QString::fromStdString(hash)));
            QPushButton* load = box->addButton(qtr("Load"), QMessageBox::AcceptRole);
            box->addButton(qtr("Don't Load"), QMessageBox::RejectRole);
            QObject::connect(box, &QMessageBox::finished, qApp, [box, load, path, hash, key] {
                asking.erase(hash);
                const bool yes = box->clickedButton() == load;
                qWarning("Native node pack: %s: %s", path.c_str(), yes ? "loaded on the person's yes (remembered for this file)" : "not loaded: the person said no (asked again next start)");
                if (!yes) {
                    refused.insert(hash);
                    return;
                }
                QSettings().setValue(key, true);
                QTimer::singleShot(0, qApp, [] { reloadNodePacks(); });
            });
            box->open();
        });
        return false;
    });
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, [] {
        NodeEditorWindow::pauseAllComputing();
        unloadNativePacks();
    });
}

}  // namespace

void reloadNodePacks()
{
    installNativePackSupport();
    std::set<std::string> off;
    for (const QString& p : QSettings().value(QStringLiteral("nodes/disabledPacks")).toStringList()) off.insert(p.toStdString());
    NodeEditorWindow::pauseAllComputing();  // batch 23: kinds are replaced; no editor computes with them meanwhile
    loadNodePacks(userNodesFolder().toStdString(), off);
    NodeEditorWindow::userKindsChangedEverywhere();
}

void setNodeCommandRunner(std::function<void(const QString&)> run) { commandRunner() = std::move(run); }

void runNodeWindowCommand(const QString& text)
{
    if (commandRunner()) commandRunner()(text);
}

void addNodeInspectorExtras(NodeEditorWindow* editor, NodeId id, QVBoxLayout* v, QWidget* body)
{
    const Node* n = editor->graph().node(id);
    if (!n) return;
    if (isScriptNode(*n)) addScriptRows(editor, id, v, body);
    addPlayerRows(editor, id, v, body);
    addPhysicsRows(editor, id, v, body);  // batch 23 card B: Live Solver's Play, Pause, Reset
    const std::string kind = n->kind;
    auto* help = new QPushButton(qtr("Help on This Node"), body);
    help->setObjectName(QStringLiteral("nodeHelp"));
    help->setToolTip(qtr("What this kind of node does, its inputs and outputs (F1)."));
    QObject::connect(help, &QPushButton::clicked, body, [editor, kind] { showNodeKindHelp(editor, kind); });
    v->addWidget(help, 0, Qt::AlignLeft);
}
