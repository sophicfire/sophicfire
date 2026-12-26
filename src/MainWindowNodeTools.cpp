// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71F (docs/commands/batch71_blender_unreal.md, "71F 节点图变成一个工具"): node graphs saved as tools in the window.
//   - At start the tools kept in the settings folder (<settings>/assets/tool-*.json, the asset library's user folder;
//     DNURBS_SETTINGS_DIR, else the application's data folder) are read and made commands (core/NodeTools.h).
//   - Each tool is listed in the menu chosen for it and on the Node Tools toolbar tab, with its icon (a built-in one or
//     one drawn from its name); clicking runs the command.
//   - The node editor's Save as Tool... (and MakeNodeTool) asks for the command's name, the names in Chinese and English,
//     the icon, the menu, the toolbar, Live, and which of the graph's inputs it asks for.
//   - MCP: nodes op=save_tool (Modeling: it writes only into the settings folder); the tool runs through run_command,
//     describe_command shows it (MainWindowMcp.cpp). The control channel's node_tool_ui (tests and pictures only).
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabBar>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include "AssetLibraryPanel.h"
#include "ControlServer.h"
#include "Language.h"
#include "MainWindow.h"
#include "NodeEditor.h"
#include "PlaceholderIcon.h"
#include "core/NodeTools.h"
#include "core/nodes/NodeFile.h"

namespace nt = dn::nodetools;

namespace {

QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }  // i18n: as is (for the AI client)
QString q(const std::string& s) { return QString::fromStdString(s); }

QString settingsBase()
{
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    return !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}

bool chinese() { return dn::currentLanguage().startsWith(QLatin1String("zh")); }

QString shownName(const nt::NodeTool& t)
{
    if (chinese() && !t.nameZh.empty()) return q(t.nameZh);
    return q(t.name.empty() ? t.command : t.name);
}

QIcon toolIcon(const nt::NodeTool& t)
{
    if (t.icon.empty() || t.icon == "generated") return PlaceholderIcon::make(q(t.command), false);
    return PlaceholderIcon::forCommand(q(t.icon), q(t.command), true);
}

// The built-in icons' ids (assets/icons/<id>.svg, in the resources).
QStringList builtinIcons()
{
    static QStringList ids = [] {
        QStringList out;
        for (const QString& f : QDir(QStringLiteral(":/assets/icons")).entryList({QStringLiteral("*.svg")}, QDir::Files, QDir::Name))
            out << f.chopped(4);
        return out;
    }();
    return ids;
}

QString inputText(const nt::ToolInput& in)
{
    switch (in.kind) {
    case nt::ToolInput::Kind::Geometry: return qtr("%1: objects to select").arg(q(in.name));
    case nt::ToolInput::Kind::Toggle: return qtr("%1: Yes or No, now %2").arg(q(in.name), q(in.def));
    case nt::ToolInput::Kind::Choice: {
        QStringList c;
        for (const auto& s : in.choices) c << q(s);
        return qtr("%1: one of %2, now %3").arg(q(in.name), c.join(QLatin1Char('|')), q(in.def));
    }
    case nt::ToolInput::Kind::Text: return qtr("%1: text, now %2").arg(q(in.name), q(in.def));  // card 77J
    case nt::ToolInput::Kind::Colour: return qtr("%1: a colour, now %2").arg(q(in.name), q(in.def));
    case nt::ToolInput::Kind::Point: return qtr("%1: a point x,y,z, now %2").arg(q(in.name), q(in.def));
    default: return qtr("%1: a number, now %2").arg(q(in.name), q(in.def));
    }
}

}  // namespace

// ---------------------------------------------------------------- start, menus and toolbar

void MainWindow::installNodeTools()
{
    nt::setFolder(QDir(settingsBase()).filePath(QStringLiteral("assets")).toStdString());
    // Names the window has as commands of its own (panels, AssetLibrary ...) and every command of the registry.
    nt::setNameTaken([this](const std::string& n) { return m_reg.commandByName(q(n)) != nullptr; });
    nt::setToolsChanged([this] {
        QPointer<MainWindow> self(this);
        QTimer::singleShot(0, this, [self] {
            if (self) self->rebuildNodeToolUi();
        });
    });
    // Card 75B (L67): a tool with Python script nodes runs only after the person's yes to that code (kept by its SHA-256
    // in the settings, not in the tool's file); asked at import and before the first run. Headless: nobody to ask, a no.
    nt::ScriptTrust trust;
    trust.known = [](const std::string& d) {
        return QSettings().value(QStringLiteral("nodes/trustedToolScripts/") + q(d)).toBool();
    };
    trust.remember = [](const std::string& d) { QSettings().setValue(QStringLiteral("nodes/trustedToolScripts/") + q(d), true); };
    trust.ask = [this](const nt::NodeTool& t, const std::vector<std::string>& scripts, const std::string& when) {
        if (headless()) return false;
        QStringList detail;
        for (const std::string& s : scripts) detail << q(s);
        if (detail.size() > 20) detail = detail.mid(0, 20) << qtr("(and %1 more)").arg(detail.size() - 20);
        detail << QString() << qtr("SHA-256 of the code: %1").arg(q(nt::scriptDigest(t)));
        const QString question =
            when == "import"
                ? qtr("The node tool %1 has %2 Python script nodes, listed below. Their code runs with your rights each time the tool runs: "
                      "it can read and change your files and use the network. Import it only if you trust where it came from.")
                : qtr("The node tool %1 has %2 Python script nodes, listed below, that you have not allowed yet. Their code runs with your "
                      "rights: it can read and change your files and use the network. Run it?");
        const bool yes = mcpAsk(when == "import" ? qtr("Import a node tool with Python?") : qtr("Run a node tool with Python?"),
                                question.arg(q(t.command)).arg(scripts.size()), detail.join(u'\n'),
                                QStringLiteral("node tool Python: ") + q(t.command));
        say(yes ? qtr("%1: its Python script nodes were allowed (asked again if the code changes).").arg(q(t.command))
                : qtr("%1: its Python script nodes were not allowed.").arg(q(t.command)));
        return yes;
    };
    nt::setScriptTrust(std::move(trust));
    std::vector<std::string> problems;
    nt::loadFolder(&problems);
    for (const std::string& p : problems) say(qtr("A node tool was not read: %1").arg(q(p)));
    rebuildNodeToolUi();
}

void MainWindow::rebuildNodeToolUi()
{
    for (const QPointer<QAction>& a : m_nodeToolActions)
        if (a) delete a.data();
    m_nodeToolActions.clear();
    const std::vector<nt::NodeTool> list = nt::tools();
    // Menus: after a separator at the end of the menu chosen.
    QSet<QMenu*> separated;
    for (const nt::NodeTool& t : list) {
        if (t.menu.empty()) continue;
        QMenu* m = m_menus.value(q(t.menu));
        if (!m) continue;
        if (!separated.contains(m)) {
            separated.insert(m);
            m_nodeToolActions << QPointer<QAction>(m->addSeparator());
        }
        const QString cmd = q(t.command);
        QAction* a = m->addAction(toolIcon(t), shownName(t), this, [this, cmd] {
            if (startNodeTool(cmd)) return;  // card 72A: a tool with a window opens its panel
            if (m_runner.active()) m_runner.input(dn::Input::escape());
            m_runner.start(cmd.toStdString());
        });
        a->setMenuRole(QAction::NoRole);
        a->setObjectName(QStringLiteral("nodeTool_") + cmd);
        a->setToolTip(qtr("%1 (node tool)").arg(cmd));
        m_nodeToolActions << QPointer<QAction>(a);
    }
    // The Node Tools toolbar tab: made when the first tool wants it, hidden while none does.
    bool any = false;
    for (const nt::NodeTool& t : list) any = any || t.toolbar;
    if (any && !m_nodeToolBar && m_toolRows && m_toolTabs) {
        m_nodeToolBar = new QToolBar(qtr("Node Tools"));
        m_nodeToolBar->setObjectName(QStringLiteral("nodeToolsBar"));
        m_nodeToolBar->setIconSize(QSize(24, 24));
        m_nodeToolBar->setMovable(false);
        m_nodeToolBar->setFloatable(false);
        m_toolRows->addWidget(m_nodeToolBar);
        m_nodeToolTab = m_toolTabs->addTab(qtr("Node Tools"));
    }
    if (m_nodeToolBar) {
        m_nodeToolBar->clear();
        for (const nt::NodeTool& t : list) {
            if (!t.toolbar) continue;
            const QString cmd = q(t.command);
            QAction* a = m_nodeToolBar->addAction(toolIcon(t), shownName(t), this, [this, cmd] {
                if (startNodeTool(cmd)) return;  // card 72A: a tool with a window opens its panel
                if (m_runner.active()) m_runner.input(dn::Input::escape());
                m_runner.start(cmd.toStdString());
            });
            a->setObjectName(QStringLiteral("nodeToolButton_") + cmd);
            a->setToolTip(QStringLiteral("%1 (%2)").arg(shownName(t), cmd));
        }
        if (m_nodeToolTab >= 0) m_toolTabs->setTabVisible(m_nodeToolTab, any);
    }
}

bool MainWindow::runNodeToolsCommand(const QString& name)
{
    if (name.trimmed().compare(QStringLiteral("MakeNodeTool"), Qt::CaseInsensitive) != 0) return false;
    makeNodeToolDialog();
    return true;
}

// ---------------------------------------------------------------- Save as Tool...

QDialog* MainWindow::buildNodeToolDialog(const QJsonObject& fill)
{
    NodeEditorWindow* ed = nodeEditor(true);
    const std::string graph = dn::nodes::writeGraph(ed->rootGraph());
    auto* d = new QDialog(this);
    d->setObjectName(QStringLiteral("nodeToolDialog"));
    d->setWindowTitle(qtr("Save Node Graph as Tool"));
    auto* form = new QFormLayout;
    auto* command = new QLineEdit(d);
    command->setObjectName(QStringLiteral("toolCommand"));
    command->setPlaceholderText(qtr("letters and digits, e.g. StackedBoxes"));
    auto* name = new QLineEdit(d);
    name->setObjectName(QStringLiteral("toolName"));
    auto* nameZh = new QLineEdit(d);
    nameZh->setObjectName(QStringLiteral("toolNameZh"));
    auto* about = new QPlainTextEdit(d);
    about->setObjectName(QStringLiteral("toolAbout"));
    about->setFixedHeight(56);
    // The icon: drawn from the name, or one of the built-in ones (typed to find it).
    auto* icon = new QComboBox(d);
    icon->setObjectName(QStringLiteral("toolIcon"));
    icon->setEditable(true);
    icon->addItem(qtr("(drawn from the name)"), QStringLiteral("generated"));
    for (const QString& id : builtinIcons()) icon->addItem(id, id);
    icon->completer()->setFilterMode(Qt::MatchContains);
    icon->completer()->setCompletionMode(QCompleter::PopupCompletion);
    auto* preview = new QLabel(d);
    preview->setFixedSize(32, 32);
    auto* iconRow = new QHBoxLayout;
    iconRow->addWidget(icon, 1);
    iconRow->addWidget(preview);
    auto showIcon = [icon, preview, command] {
        nt::NodeTool t;
        t.command = command->text().trimmed().isEmpty() ? std::string("Tool") : command->text().trimmed().toStdString();
        const QString id = icon->currentIndex() > 0 && icon->currentText() == icon->itemText(icon->currentIndex()) ? icon->currentData().toString()
                           : builtinIcons().contains(icon->currentText())                                         ? icon->currentText()
                                                                                                                   : QStringLiteral("generated");
        t.icon = id.toStdString();
        preview->setPixmap(toolIcon(t).pixmap(28, 28));
    };
    connect(icon, &QComboBox::currentTextChanged, d, showIcon);
    connect(command, &QLineEdit::textChanged, d, showIcon);
    // Where it goes: one of the menus (or none), the Node Tools toolbar.
    auto* menu = new QComboBox(d);
    menu->setObjectName(QStringLiteral("toolMenu"));
    menu->addItem(qtr("(no menu)"), QString());
    for (const QString& id : m_reg.layout().menubar)
        if (const Menu* def = m_reg.menu(id); def && id != u"menu.rhino_8") menu->addItem(qtr(def->label), id);
    auto* toolbar = new QCheckBox(qtr("On the Node Tools toolbar"), d);
    toolbar->setObjectName(QStringLiteral("toolToolbar"));
    toolbar->setChecked(true);
    auto* live = new QCheckBox(qtr("Keep results live (they follow their input objects)"), d);
    live->setObjectName(QStringLiteral("toolLive"));
    // The inputs: every candidate, ticked; geometry inputs ask for objects, the others are options.
    auto* inputs = new QListWidget(d);
    inputs->setObjectName(QStringLiteral("toolInputs"));
    inputs->setMinimumHeight(110);
    dn::nodes::Graph g;
    dn::nodes::readGraph(graph, g);
    for (const nt::ToolInput& in : nt::candidateInputs(g)) {
        auto* it = new QListWidgetItem(inputText(in), inputs);
        it->setData(Qt::UserRole, qint64(in.node));
        it->setData(Qt::UserRole + 1, q(in.port));
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Checked);
    }
    if (inputs->count() == 0) new QListWidgetItem(qtr("(the graph has no inputs: the tool only runs it)"), inputs);
    form->addRow(qtr("Command name"), command);
    form->addRow(qtr("Name"), name);
    form->addRow(qtr("Chinese name"), nameZh);
    form->addRow(qtr("Description"), about);
    form->addRow(qtr("Icon"), iconRow);
    form->addRow(qtr("Menu"), menu);
    form->addRow(QString(), toolbar);
    form->addRow(QString(), live);
    form->addRow(qtr("Inputs"), inputs);
    auto* note = new QLabel(qtr("Pick from Model nodes ask for objects; numbers, switches and choices become options typed Name=Value."), d);
    note->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, d);
    connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
    auto* lay = new QVBoxLayout(d);
    lay->addLayout(form);
    lay->addWidget(note);
    lay->addWidget(buttons);
    // Filled from `fill` (a tool saved before by that command, the control channel's pictures).
    command->setText(fill.value(QStringLiteral("command")).toString());
    name->setText(fill.value(QStringLiteral("name")).toString());
    nameZh->setText(fill.value(QStringLiteral("name_zh")).toString());
    about->setPlainText(fill.value(QStringLiteral("description")).toString());
    if (const QString ic = fill.value(QStringLiteral("icon")).toString(); !ic.isEmpty()) {
        const int i = icon->findData(ic);
        if (i >= 0) icon->setCurrentIndex(i);
    }
    if (const QString m = fill.value(QStringLiteral("menu")).toString(); !m.isEmpty()) {
        const int i = menu->findData(m);
        if (i >= 0) menu->setCurrentIndex(i);
    }
    if (fill.contains(QStringLiteral("toolbar"))) toolbar->setChecked(fill.value(QStringLiteral("toolbar")).toBool());
    live->setChecked(fill.value(QStringLiteral("live")).toBool());
    showIcon();
    // Save: the tool made and kept; the dialog stays open with the reason when it cannot be.
    connect(buttons, &QDialogButtonBox::accepted, d, [this, d, graph, command, name, nameZh, about, icon, menu, toolbar, live, inputs] {
        QJsonObject req{{"command", command->text().trimmed()},
                        {"name", name->text().trimmed()},
                        {"name_zh", nameZh->text().trimmed()},
                        {"description", about->toPlainText().trimmed()},
                        {"menu", menu->currentData().toString()},
                        {"toolbar", toolbar->isChecked()},
                        {"live", live->isChecked()},
                        {"graph", q(graph)}};
        QString iconId = QStringLiteral("generated");
        if (builtinIcons().contains(icon->currentText())) iconId = icon->currentText();
        req["icon"] = iconId;
        QJsonArray chosen;
        bool all = true;
        for (int i = 0; i < inputs->count(); ++i) {
            QListWidgetItem* it = inputs->item(i);
            if (!(it->flags() & Qt::ItemIsUserCheckable)) continue;
            if (it->checkState() == Qt::Checked) chosen.append(it->data(Qt::UserRole).toLongLong());
            else all = false;
        }
        if (!all) req["inputs"] = chosen;
        const QJsonObject r = saveNodeTool(req, false);
        if (!r.value(QStringLiteral("ok")).toBool()) {
            say(qtr("Not saved as a tool: %1").arg(r.value(QStringLiteral("error")).toString()));
            return;
        }
        d->accept();
    });
    return d;
}

void MainWindow::makeNodeToolDialog()
{
    if (headless()) {
        say(qtr("Save as Tool asks for the tool's names: through MCP use nodes op=save_tool command=..."));
        return;
    }
    NodeEditorWindow* ed = nodeEditor(false);
    if (!ed || ed->rootGraph().nodes().empty()) {
        say(qtr("The node editor has no graph to save as a tool: make one in the node editor first (NodeEditor)."));
        return;
    }
    QDialog* d = buildNodeToolDialog({});
    d->exec();
    d->deleteLater();
}

// The tool made from the request (command, name, name_zh, description(_zh), icon, menu, toolbar, live, inputs [node ids],
// names {node id: name}, graph: the text, else the node editor's) and kept.
namespace {
// A node named in a request: a number, or "9/3" (node 3 inside subnet 9; deeper: "9/4/3").
bool nodePathOf(const QJsonValue& v, std::vector<dn::nodes::NodeId>& inside, dn::nodes::NodeId& node)
{
    if (v.isDouble()) {
        node = dn::nodes::NodeId(v.toVariant().toULongLong());
        return node != 0;
    }
    if (!v.isString()) return false;
    const QStringList parts = v.toString().split(u'/', Qt::SkipEmptyParts);
    if (parts.isEmpty()) return false;
    for (int i = 0; i < parts.size(); ++i) {
        bool ok = false;
        const qulonglong id = parts[i].trimmed().toULongLong(&ok);
        if (!ok || id == 0) return false;
        if (i + 1 < parts.size()) inside.push_back(dn::nodes::NodeId(id));
        else node = dn::nodes::NodeId(id);
    }
    return true;
}

QJsonObject toolInputJson(const nt::ToolInput& i)
{
    QJsonObject o{{"name", q(i.name)}, {"kind", QLatin1String(nt::kindWord(i.kind))}};
    if (i.inside.empty()) o["node"] = qint64(i.node);
    else {
        QString path;
        for (dn::nodes::NodeId id : i.inside) path += QString::number(qulonglong(id)) + u'/';
        o["node"] = path + QString::number(qulonglong(i.node));
    }
    if (!i.port.empty()) o["port"] = q(i.port);
    if (i.isOption()) o["default"] = q(i.def);
    if (!i.choices.empty()) {
        QJsonArray c;
        for (const auto& s : i.choices) c.append(q(s));
        o["choices"] = c;
    }
    if (std::isfinite(i.min)) o["min"] = i.min;
    if (std::isfinite(i.max)) o["max"] = i.max;
    if (!i.help.empty()) o["help"] = q(i.help);
    return o;
}
}  // namespace

QJsonObject MainWindow::saveNodeTool(const QJsonObject& req, bool ai)
{
    nt::MakeRequest r;
    if (req.value(QStringLiteral("graph")).isString()) r.graph = req.value(QStringLiteral("graph")).toString().toStdString();
    else {
        NodeEditorWindow* ed = nodeEditor(false);
        if (!ed || ed->rootGraph().nodes().empty()) return fail(QStringLiteral("The node editor has no graph to save as a tool (nodes op=build or add makes one)."));
        r.graph = dn::nodes::writeGraph(ed->rootGraph());
    }
    r.command = req.value(QStringLiteral("command")).toString().trimmed().toStdString();
    r.name = req.value(QStringLiteral("name")).toString().toStdString();
    r.nameZh = req.value(QStringLiteral("name_zh")).toString().toStdString();
    r.description = req.value(QStringLiteral("description")).toString().toStdString();
    r.descriptionZh = req.value(QStringLiteral("description_zh")).toString().toStdString();
    r.icon = req.value(QStringLiteral("icon")).toString(QStringLiteral("generated")).toStdString();
    r.menu = req.value(QStringLiteral("menu")).toString().toStdString();
    if (!r.menu.empty() && !m_reg.menu(q(r.menu))) {
        // A menu's label ("Tools", "Solid") is taken too.
        for (const QString& id : m_reg.layout().menubar)
            if (const Menu* def = m_reg.menu(id); def && def->label.compare(q(r.menu), Qt::CaseInsensitive) == 0) r.menu = id.toStdString();
        if (!m_reg.menu(q(r.menu))) return fail(QStringLiteral("No menu %1 (menu.tools, menu.solid ..., or a top menu's name: Tools, Solid).").arg(q(r.menu)));
    }
    r.toolbar = req.value(QStringLiteral("toolbar")).toBool(true);
    r.live = req.value(QStringLiteral("live")).toBool(false);
    r.author = ai ? "AI" : "me";
    for (const auto& v : req.value(QStringLiteral("inputs")).toArray()) r.inputs.push_back(dn::nodes::NodeId(v.toVariant().toULongLong()));
    const QJsonObject names = req.value(QStringLiteral("names")).toObject();
    for (auto it = names.begin(); it != names.end(); ++it) r.names[dn::nodes::NodeId(it.key().toULongLong())] = it.value().toString().toStdString();
    // Card TOOL-IF (docs/commands/tool_interface.md): inputs of any node made options by naming them, help and ranges for
    // options, what the tool reports.
    r.autoInputs = req.value(QStringLiteral("auto_inputs")).toBool(true);
    for (const auto& v : req.value(QStringLiteral("expose")).toArray()) {
        const QJsonObject o = v.toObject();
        nt::MakeRequest::Expose e;
        if (!nodePathOf(o.value(QStringLiteral("node")), e.inside, e.node))
            return fail(QStringLiteral("save_tool expose: each item names a node, {\"node\": 7, \"port\": \"Factor\"} (inside a subnet: \"node\": \"9/3\", "
                                       "node 3 inside subnet 9; nodes op=tool_inputs lists what can be named)."));
        for (const auto& s : o.value(QStringLiteral("inside")).toArray()) e.inside.push_back(dn::nodes::NodeId(s.toVariant().toULongLong()));
        e.port = o.value(QStringLiteral("port")).toString().toStdString();
        e.name = o.value(QStringLiteral("name")).toString().toStdString();
        e.help = o.value(QStringLiteral("help")).toString().toStdString();
        if (o.value(QStringLiteral("min")).isDouble()) e.min = o.value(QStringLiteral("min")).toDouble();
        if (o.value(QStringLiteral("max")).isDouble()) e.max = o.value(QStringLiteral("max")).toDouble();
        r.expose.push_back(std::move(e));
    }
    const QJsonObject helps = req.value(QStringLiteral("help")).toObject();
    for (auto it = helps.begin(); it != helps.end(); ++it) r.help[it.key().toStdString()] = it.value().toString().toStdString();
    const QJsonObject ranges = req.value(QStringLiteral("ranges")).toObject();
    for (auto it = ranges.begin(); it != ranges.end(); ++it) {
        const QJsonArray a = it.value().toArray();
        if (a.size() != 2 || (!a[0].isDouble() && !a[1].isDouble()))
            return fail(QStringLiteral("save_tool ranges: {\"Height\": [0, 50]} (null for a side without a limit)."));
        r.ranges[it.key().toStdString()] = {a[0].isDouble() ? a[0].toDouble() : -std::numeric_limits<double>::infinity(),
                                             a[1].isDouble() ? a[1].toDouble() : std::numeric_limits<double>::infinity()};
    }
    for (const auto& v : req.value(QStringLiteral("outputs")).toArray()) {
        nt::ToolOutput u;
        const QJsonObject o = v.toObject();
        std::vector<dn::nodes::NodeId> inside;
        if (!nodePathOf(v.isObject() ? o.value(QStringLiteral("node")) : v, inside, u.node) || !inside.empty())
            return fail(QStringLiteral("save_tool outputs: each item names a node of the graph and its output, {\"node\": 12, \"port\": \"Area\", "
                                       "\"name\": \"Area\"} (an output inside a subnet: bring it out through a Subnet Output; nodes op=tool_inputs "
                                       "lists what can be reported)."));
        u.port = o.value(QStringLiteral("port")).toString().toStdString();
        u.name = o.value(QStringLiteral("name")).toString().toStdString();
        u.help = o.value(QStringLiteral("help")).toString().toStdString();
        r.outputs.push_back(std::move(u));
    }
    std::string why;
    const auto t = nt::makeTool(r, &why);
    if (!t) return fail(q(why) + QStringLiteral("."));
    const bool replaced = nt::findTool(t->command) != nullptr;
    if (!nt::saveTool(*t, &why)) return fail(q(why) + QStringLiteral("."));
    // Card 75B: the node editor's graph is trusted as the person (or an AI client, after the yes op=script asks) made it;
    // graph text given with the request is not: a tool from it with Python is asked about before it runs.
    if (!req.value(QStringLiteral("graph")).isString()) nt::trustScripts(*t);
    say((ai ? QStringLiteral("[AI] ") : QString()) + qtr("Node tool %1 saved: it is a command now (%2).").arg(q(t->command), q(nt::exampleLine(*t))));
    if (m_assetPanel) m_assetPanel->refresh();
    QJsonArray ins;
    for (const nt::ToolInput& i : t->inputs) ins.append(toolInputJson(i));
    QJsonArray outs;
    QStringList reported;
    for (const nt::ToolOutput& u : t->outputs) {
        QJsonObject o{{"name", q(u.name)}, {"node", qint64(u.node)}, {"port", q(u.port)}};
        if (!u.help.empty()) o["help"] = q(u.help);
        outs.append(o);
        reported << q(u.name);
    }
    QJsonObject res{{"ok", true},
                    {"command", q(t->command)},
                    {"replaced", replaced},
                    {"inputs", ins},
                    {"example", q(nt::exampleLine(*t))},
                    {"asset", QStringLiteral("user:tool-") + q(t->command).toLower()},
                    {"said", QStringLiteral("Node tool %1 saved (in your asset library; it comes back at each start). Run it with run_command \"%2\" "
                                            "(objects selected first, or given at its prompt); describe_command %1 shows its inputs; Live=Yes keeps "
                                            "the results following their input objects.")
                                 .arg(q(t->command), q(nt::exampleLine(*t))) +
                                 (reported.isEmpty() ? QString()
                                                     : QStringLiteral(" Each run's answer reports %1; on a live result get_object shows them and "
                                                                      "set_history_value changes an option by its name.")
                                                           .arg(reported.join(QStringLiteral(", "))))}};
    if (!outs.isEmpty()) res["reports"] = outs;
    return res;
}

// Card TOOL-IF: nodes op=tool_inputs: what the node editor's graph offers a tool: the inputs that are options by
// themselves, every other input that can be made one by naming it (save_tool expose=), and the outputs that can be
// reported (save_tool outputs=), with what they hold now.
QJsonObject MainWindow::nodeToolInputsRequest(const QJsonObject&)
{
    NodeEditorWindow* ed = nodeEditor(false);
    if (!ed || ed->rootGraph().nodes().empty()) return fail(QStringLiteral("The node editor has no graph (nodes op=build or add makes one)."));
    const dn::nodes::Graph& g = ed->rootGraph();
    QJsonArray automatic, can, outs;
    for (const nt::ToolInput& i : nt::candidateInputs(g)) automatic.append(toolInputJson(i));
    for (const nt::ToolInput& i : nt::exposableInputs(g)) {
        QJsonObject o = toolInputJson(i);
        o.remove(QStringLiteral("name"));
        o["label"] = q(i.label);
        can.append(o);
    }
    for (const nt::ToolOutput& u : nt::reportableOutputs(g)) outs.append(QJsonObject{{"node", qint64(u.node)}, {"port", q(u.port)}, {"now", q(u.help)}});
    return {{"ok", true},
            {"automatic", automatic},
            {"can_expose", can},
            {"can_report", outs},
            {"said", QStringLiteral("automatic: options without being named (save_tool inputs=[node ids] keeps only some, auto_inputs=false none). "
                                    "can_expose: made options by naming them, save_tool expose=[{\"node\": N or \"S/N\" inside subnet S, \"port\": "
                                    "P, \"name\": ..., \"min\": ..., \"max\": ..., \"help\": ...}]. can_report: said after each run, save_tool "
                                    "outputs=[{\"node\": N, \"port\": P, \"name\": ...}] (computed outputs only: compute the graph first).")}};
}

// ---------------------------------------------------------------- the control channel (tests and pictures only)

QJsonObject MainWindow::nodeToolUiRequest(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString();
    if (op == u"dialog") {
        // The Save as Tool window filled as asked, shown, grabbed to `path`, closed (nothing saved).
        // Not shown: a window shown while a request is answered answers it at once ("opened"); grab draws it off screen.
        QDialog* d = buildNodeToolDialog(req);
        d->ensurePolished();
        d->adjustSize();
        d->resize(std::max(d->width(), 520), d->height());
        const QString path = req.value(QStringLiteral("path")).toString();
        const bool ok = path.isEmpty() || d->grab().save(path);
        QJsonArray items;
        if (auto* list = d->findChild<QListWidget*>(QStringLiteral("toolInputs")))
            for (int i = 0; i < list->count(); ++i) items.append(list->item(i)->text());
        d->close();
        d->deleteLater();
        return {{"ok", ok}, {"path", path}, {"inputs", items}};
    }
    if (op == u"menu") {
        // A menu opened where it drops from the menu bar, grabbed to `path`, closed.
        QMenu* m = m_menus.value(req.value(QStringLiteral("menu")).toString(QStringLiteral("menu.tools")));
        if (!m) return fail(QStringLiteral("No menu %1.").arg(req.value(QStringLiteral("menu")).toString()));
        QJsonArray texts;
        for (QAction* a : m->actions())
            if (!a->isSeparator()) texts.append(a->text());
        const QString path = req.value(QStringLiteral("path")).toString();
        bool ok = true;
        if (!path.isEmpty()) {
            m->popup(mapToGlobal(QPoint(40, 0)));
            for (int i = 0; i < 5; ++i) QCoreApplication::processEvents();
            ok = m->grab().save(path);
            m->hide();
        }
        return {{"ok", ok}, {"items", texts}};
    }
    if (op == u"toolbar") {
        // The Node Tools tab shown; its buttons.
        if (!m_nodeToolBar || m_nodeToolTab < 0) return fail(QStringLiteral("No node tool is on the toolbar."));
        m_toolTabs->setCurrentIndex(m_nodeToolTab);
        QJsonArray buttons;
        for (QAction* a : m_nodeToolBar->actions()) buttons.append(QJsonObject{{"text", a->text()}, {"tip", a->toolTip()}});
        const QString path = req.value(QStringLiteral("path")).toString();
        bool ok = true;
        if (!path.isEmpty()) {
            for (int i = 0; i < 3; ++i) QCoreApplication::processEvents();
            QWidget* area = m_toolRows ? m_toolRows->parentWidget() : nullptr;
            ok = area && area->grab().save(path);
        }
        return {{"ok", ok}, {"buttons", buttons}};
    }
    if (op == u"press") {
        // A tool's button on the Node Tools toolbar (or its menu item) triggered.
        const QString cmd = req.value(QStringLiteral("command")).toString();
        if (m_nodeToolBar)
            for (QAction* a : m_nodeToolBar->actions())
                if (a->objectName().compare(QStringLiteral("nodeToolButton_") + cmd, Qt::CaseInsensitive) == 0) {
                    a->trigger();
                    return {{"ok", true}, {"running", q(m_runner.runningName())}};
                }
        for (const QPointer<QAction>& a : m_nodeToolActions)
            if (a && a->objectName().compare(QStringLiteral("nodeTool_") + cmd, Qt::CaseInsensitive) == 0) {
                a->trigger();
                return {{"ok", true}, {"running", q(m_runner.runningName())}};
            }
        return fail(QStringLiteral("No button or menu item for the node tool %1.").arg(cmd));
    }
    return fail(QStringLiteral("node_tool_ui takes op=dialog | menu | toolbar | press."));
}
