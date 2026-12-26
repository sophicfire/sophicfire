// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The MCP service's side in the window (docs/commands/mcp.md): requests that come through `DNURBS --mcp` (marked
// "via": "mcp") are held to the permission the user chose here (read only, modeling, full; the client cannot change
// it), file commands that write files are asked about first, the status bar's AI mark shows a dot while a client is connected, and
// Tools > Copy MCP Setup puts the client's setup on the clipboard. Also three requests any client may use: commands
// (search the registry), markup (the latest marked-up problem) and select (objects by id).

#include "AppPlaces.h"
#include "core/PausedDomains.h"  // card PAUSEAI
#include "MainWindow.h"

#include <deque>

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QVBoxLayout>
#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QLocalSocket>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSettings>
#include <QToolButton>

#include "ControlServer.h"
#include <QDirIterator>
#include <map>

#include "core/NodeTools.h"
#include "core/ObjectDesign.h"  // batch 32C
#include "core/CommandGuides.h"
#include "core/CommandSchema.h"
#include "core/CommandSearch.h"
#include "core/ObjectInfo.h"
#include "core/ViewImages.h"
#include "McpConfig.h"
#include "Language.h"
#include "Registry.h"

namespace {

QJsonObject mcpFail(const QString& why) { return {{"ok", false}, {"error", why}}; }

const char* const kTierKey = "ai/mcpPermission";

QString tierName(int t) { return t <= 0 ? QStringLiteral("Read") : t == 1 ? QStringLiteral("Modeling") : QStringLiteral("Full"); }

// The command a typed line starts with, without the "-", "_" and "!" a macro may put before it.
QString firstWord(const QString& line)
{
    QString w = line.trimmed().section(QRegularExpression(QStringLiteral("\\s+")), 0, 0);
    while (!w.isEmpty() && (w.front() == u'-' || w.front() == u'_' || w.front() == u'!' || w.front() == u'\'')) w.remove(0, 1);
    return w;
}

// Batch 30A (docs/commands/ai_native_schema.md): every command's structure, walked from the command when DNURBS was built
// (tools/command_schema), by lower-case name.
const std::map<std::string, dn::CommandSchema>& builtSchemas()
{
    static const std::map<std::string, dn::CommandSchema> m = [] {
        std::map<std::string, dn::CommandSchema> out;
        QFile f(QStringLiteral(":/mcp/command_schema.json"));
        if (!f.open(QIODevice::ReadOnly)) return out;
        for (auto& s : dn::parseCommandSchemas(f.readAll().toStdString())) {
            std::string k = s.name;
            for (char& c : k) c = char(std::tolower(static_cast<unsigned char>(c)));
            out.emplace(k, std::move(s));
        }
        return out;
    }();
    return m;
}

const dn::CommandSchema* builtSchema(const QString& name)
{
    const auto& m = builtSchemas();
    const auto it = m.find(name.toLower().toStdString());
    return it == m.end() ? nullptr : &it->second;
}

}  // namespace

// The node editor's side panel lists a command node's options and steps from it (the user, 2026-12-07).
const dn::CommandSchema* builtCommandSchema(const std::string& name) { return builtSchema(QString::fromStdString(name)); }

int MainWindow::mcpTier() const
{
    const QString t = QSettings().value(QLatin1String(kTierKey), QStringLiteral("Modeling")).toString();
    return t == u"Read" ? 0 : t == u"Full" ? 2 : 1;
}

void MainWindow::setMcpTier(int tier)
{
    QSettings().setValue(QLatin1String(kTierKey), tierName(tier));
    for (int i = 0; i < m_mcpTierActions.size(); ++i) {
        const QSignalBlocker block(m_mcpTierActions[i]);
        m_mcpTierActions[i]->setChecked(i == tier);
    }
    updateAiBadgeMcp();
    // 2026-12-24: the folders allowed for writing in this session are taken back with any change of the permission.
    if (!m_mcpWriteFolders.isEmpty()) say(qtr("[AI] the folders allowed for writing in this session are no longer allowed (the MCP permission was set)."));
    m_mcpWriteFolders.clear();
    m_mcpWrittenFiles.clear();
}

void MainWindow::addMcpMenu(QMenu* tools)
{
    QMenu* perm = tools->addMenu(qtr("MCP Permissions"));
    perm->setToolTip(qtr("What an AI client connected through MCP may do (Sophicfire --mcp); the client cannot change it"));
    auto* group = new QActionGroup(perm);
    const QString labels[] = {qtr("Read Only (look at the model and the views)"), qtr("Modeling (also run commands, change the model)"),
                              qtr("Full (also open, save, import and export files; asked before saving or exporting)")};
    for (int i = 0; i < 3; ++i) {
        QAction* a = perm->addAction(labels[i]);
        a->setCheckable(true);
        group->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] { setMcpTier(i); });
        m_mcpTierActions.push_back(a);
    }
    setMcpTier(mcpTier());
    tools->addAction(qtr("Connect an AI Client..."), this, &MainWindow::copyMcpSetup)
        ->setToolTip(qtr("Connects an AI client (Claude Desktop, Claude Code or another MCP client) to Sophicfire"));
}

namespace {

// Claude Desktop's settings file (DNURBS_CLAUDE_DESKTOP_CONFIG: another one, for my own tests; never the user's then).
QString claudeDesktopConfig()
{
    const QByteArray env = qgetenv("DNURBS_CLAUDE_DESKTOP_CONFIG");
    if (!env.isEmpty()) return QString::fromUtf8(env);
    return dn::supportRoot() + QStringLiteral("/Claude/claude_desktop_config.json");
}

// 修正 2026-11-19 (user: DNURBS was not in Claude Desktop's settings after adding it): Claude Desktop, while it runs, writes
// the whole file again from what it holds (its preferences), and so drops what was added meanwhile. Whether it is
// running (DNURBS_CLAUDE_DESKTOP_RUNNING=0/1: my own tests say so instead).
bool claudeDesktopRunning()
{
    const QByteArray env = qgetenv("DNURBS_CLAUDE_DESKTOP_RUNNING");
    if (!env.isEmpty()) return env == "1";
    QProcess ps;
#ifdef Q_OS_WIN
    ps.start(QStringLiteral("tasklist"), {QStringLiteral("/FI"), QStringLiteral("IMAGENAME eq Claude.exe"), QStringLiteral("/NH"), QStringLiteral("/FO"), QStringLiteral("CSV")});
    return ps.waitForFinished(5000) && ps.readAllStandardOutput().contains("\"Claude.exe\"");
#endif
    ps.start(QStringLiteral("/bin/ps"), {QStringLiteral("-axo"), QStringLiteral("comm=")});
    if (!ps.waitForFinished(3000)) return false;
    for (const QByteArray& line : ps.readAllStandardOutput().split('\n'))
        if (line.trimmed().endsWith("/Claude.app/Contents/MacOS/Claude")) return true;
    return false;
}

// The name of our entry in the settings file: "sophicfire", or "dnurbs" when one was added before the rename (2026-11-24;
// that one is kept and pointed at this copy, so the AI's tools keep their names); empty when there is none.
QString claudeDesktopEntry(const QString& config)
{
    QFile f(config);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QJsonObject servers = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("mcpServers")).toObject();
    for (const QString& name : {QStringLiteral("sophicfire"), QStringLiteral("dnurbs")})
        if (servers.contains(name)) return name;
    return {};
}
bool claudeDesktopHasDnurbs(const QString& config) { return !claudeDesktopEntry(config).isEmpty(); }

}  // namespace

// 修正 2026-11-19 (user: most people will not edit a settings file themselves): a window that connects the client for
// them: Claude Desktop's settings changed by DNURBS (asked first, the old file kept), or a sentence to paste to the AI
// (Claude Code, other clients), with the JSON. It also shows whether AI control is on and the permission.
void MainWindow::copyMcpSetup()
{
    // The place written into other programs' settings has to last: run from the disk image (or from the copy macOS makes
    // of a just-downloaded app), it is the Applications folder, where the app goes.
    QString exe = QCoreApplication::applicationFilePath();
    if (exe.startsWith(QStringLiteral("/Volumes/")) || exe.contains(QStringLiteral("/AppTranslocation/")))
        exe = QStringLiteral("/Applications/Sophicfire.app/Contents/MacOS/Sophicfire");
    const QString json = QStringLiteral("{\n  \"mcpServers\": {\n    \"sophicfire\": {\n      \"command\": \"%1\",\n      \"args\": [\"--mcp\"]\n    }\n  }\n}").arg(exe);
    QDialog dlg(this);
    dlg.setObjectName(QStringLiteral("mcpConnect"));
    dlg.setWindowTitle(qtr("Connect an AI Client"));
    auto* box = new QVBoxLayout(&dlg);
    box->setSpacing(10);

    // AI control and the permission.
    auto* top = new QHBoxLayout;
    auto* state = new QLabel(&dlg);
    auto* turnOn = new QPushButton(qtr("Turn On AI Control"), &dlg);
    auto refresh = [this, state, turnOn] {
        state->setText(aiControl() ? qtr("AI control is on.") : qtr("AI control is off: turn it on so the client can reach Sophicfire."));
        turnOn->setVisible(!aiControl());
    };
    connect(turnOn, &QPushButton::clicked, &dlg, [this, refresh] {
        setAiControl(true);
        refresh();
    });
    refresh();
    top->addWidget(state, 1);
    top->addWidget(turnOn);
    box->addLayout(top);
    auto* permRow = new QHBoxLayout;
    permRow->addWidget(new QLabel(qtr("What the AI may do:"), &dlg));
    auto* perm = new QComboBox(&dlg);
    perm->setObjectName(QStringLiteral("mcpPermission"));
    perm->addItems({qtr("Read Only (look at the model and the views)"), qtr("Modeling (also run commands, change the model)"),
                    qtr("Full (also open, save, import and export files; asked before saving or exporting)")});
    perm->setCurrentIndex(mcpTier());
    connect(perm, qOverload<int>(&QComboBox::activated), this, [this](int i) { setMcpTier(i); });
    permRow->addWidget(perm, 1);
    box->addLayout(permRow);

    auto section = [&](const QString& title, const QString& text) {
        auto* t = new QLabel(QStringLiteral("<b>%1</b>").arg(title.toHtmlEscaped()), &dlg);
        box->addWidget(t);
        auto* l = new QLabel(text, &dlg);
        l->setWordWrap(true);
        box->addWidget(l);
    };
    auto copyRow = [&](const QString& text, const char* name, int lines) {
        auto* row = new QHBoxLayout;
        auto* edit = new QPlainTextEdit(text, &dlg);
        edit->setObjectName(QString::fromLatin1(name));
        edit->setReadOnly(true);
        edit->setFixedHeight(edit->fontMetrics().lineSpacing() * lines + 14);  // its wrapped lines, whole
        auto* copy = new QPushButton(qtr("Copy"), &dlg);
        copy->setObjectName(QString::fromLatin1(name) + QStringLiteral("Copy"));
        connect(copy, &QPushButton::clicked, &dlg, [this, text] {
            QApplication::clipboard()->setText(text);
            say(qtr("Copied: paste it to your AI."));
        });
        row->addWidget(edit, 1);
        row->addWidget(copy, 0, Qt::AlignTop);
        box->addLayout(row);
    };

    // Claude Desktop: DNURBS adds itself to its settings.
    const QString config = claudeDesktopConfig();
    const bool desktopThere = QFileInfo(QFileInfo(config).absolutePath()).isDir();
    section(qtr("Claude Desktop"), desktopThere ? qtr("Quit Claude Desktop first, then let Sophicfire add itself to its settings (you are asked "
                                                      "first; the old file is kept); then open Claude Desktop again.")
                                                : qtr("Claude Desktop is not on this computer (its settings folder is not there)."));
    // What its settings hold now (read from the file each time, so a change Claude Desktop wrote over shows).
    auto* desktopState = new QLabel(&dlg);
    desktopState->setObjectName(QStringLiteral("mcpDesktopState"));
    desktopState->setWordWrap(true);
    auto showDesktopState = [desktopState, config, desktopThere] {
        if (!desktopThere) return desktopState->setVisible(false);
        const bool has = claudeDesktopHasDnurbs(config);
        desktopState->setText(has ? qtr("Claude Desktop's settings have Sophicfire now.") : qtr("Claude Desktop's settings do not have Sophicfire yet."));
        desktopState->setStyleSheet(has ? QStringLiteral("color: #1A7F37;") : QStringLiteral("color: #9A6700;"));
    };
    showDesktopState();
    box->addWidget(desktopState);
    auto* add = new QPushButton(qtr("Add Sophicfire to Claude Desktop"), &dlg);
    add->setObjectName(QStringLiteral("mcpAddDesktop"));
    add->setEnabled(desktopThere);
    connect(add, &QPushButton::clicked, &dlg, [this, &dlg, config, exe, showDesktopState] {
        // Claude Desktop running would write its own settings over this change: it has to be quit first.
        while (claudeDesktopRunning()) {
            QMessageBox ask(QMessageBox::Information, qtr("Quit Claude Desktop first"),
                            qtr("Claude Desktop is running. While it runs it writes its settings file again from what it holds, so "
                                "Sophicfire added now would be lost.\n\nQuit Claude Desktop (Claude > Quit Claude), then press \"Quit, Add\". "
                                "Open Claude Desktop again afterwards."),
                            QMessageBox::Cancel, &dlg);
            QPushButton* again = ask.addButton(qtr("Quit, Add"), QMessageBox::AcceptRole);
            ask.exec();
            if (ask.clickedButton() != again) return;
        }
        const QString entry = claudeDesktopEntry(config).isEmpty() ? QStringLiteral("sophicfire") : claudeDesktopEntry(config);
        const auto answer = QMessageBox::question(
            &dlg, qtr("Change Claude Desktop's settings?"),
            qtr("Sophicfire will add itself as the MCP server \"%3\" in\n%1\n\nIts other settings stay as they are, and the file as it is now is kept "
                "beside it (%2). Go on?")
                .arg(config, QFileInfo(config).fileName() + QStringLiteral(".sophicfire-backup"), entry),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (answer != QMessageBox::Yes) return;
        // The file's text with only DNURBS's entry put in (the other servers and settings left as they are, byte for
        // byte), checked to read back as the old settings plus this one (修正 2026-11-19, user: do not break other MCPs).
        QString old;
        QFile f(config);
        if (f.exists()) {
            if (!f.open(QIODevice::ReadOnly)) {
                QMessageBox::warning(&dlg, qtr("Not changed"), qtr("Claude Desktop's settings could not be read: %1").arg(f.errorString()));
                return;
            }
            old = QString::fromUtf8(f.readAll());
            f.close();
        }
        QString why;
        const auto changed = mcpConfigWith(old, entry, QJsonObject{{"command", exe}, {"args", QJsonArray{"--mcp"}}}, &why);
        if (!changed) {
            QMessageBox::warning(&dlg, qtr("Not changed"),
                                 qtr("Sophicfire left Claude Desktop's settings file alone: %1. Use the text below instead.").arg(why));
            return;
        }
        if (f.exists()) {
            const QString backup = config + QStringLiteral(".sophicfire-backup");
            QFile::remove(backup);
            if (!QFile::copy(config, backup)) {
                QMessageBox::warning(&dlg, qtr("Not changed"), qtr("The old settings could not be kept beside it, so nothing was changed."));
                return;
            }
        }
        QSaveFile out(config);
        if (!out.open(QIODevice::WriteOnly) || out.write(changed->toUtf8()) < 0 || !out.commit()) {
            QMessageBox::warning(&dlg, qtr("Not changed"), qtr("Claude Desktop's settings could not be written: %1").arg(out.errorString()));
            return;
        }
        showDesktopState();
        say(qtr("Sophicfire was added to Claude Desktop (%1). Open Claude Desktop now, then ask it to use Sophicfire.").arg(config));
        QMessageBox::information(&dlg, qtr("Added"), qtr("Done. Open Claude Desktop now; then you can ask it to work in Sophicfire."));
    });
    box->addWidget(add, 0, Qt::AlignLeft);

    // Claude Code and other clients that run commands: a sentence for the AI.
    section(qtr("Claude Code (or another AI that can run terminal commands)"), qtr("Copy this and paste it to the AI:"));
    copyRow(qtr("Please add Sophicfire as an MCP server: run  claude mcp add sophicfire -- \"%1\" --mcp  and tell me when it is ready "
                "(and whether I need to start a new session).")
                .arg(exe),
            "mcpCodeText", 4);
    section(qtr("Another AI client"), qtr("Copy this and paste it to the AI, or add it to the client's MCP settings yourself:"));
    copyRow(qtr("Please add this MCP server to your MCP settings, then tell me what to restart:") + QStringLiteral("\n") + json, "mcpOtherText", 11);

    auto* close = new QPushButton(qtr("Close"), &dlg);
    connect(close, &QPushButton::clicked, &dlg, &QDialog::accept);
    box->addWidget(close, 0, Qt::AlignRight);
    dlg.resize(560, dlg.sizeHint().height());
    dlg.exec();
}

void MainWindow::updateAiBadgeMcp()
{
    if (!m_aiBadge) return;
    const bool connected = m_mcpClients > 0;
    m_aiBadge->setText(connected ? QStringLiteral("AI ●") : QStringLiteral("AI"));  // i18n: as is
    QString tip = qtr("AI control is on: an AI client on this computer can see and work this window. Click to turn it off.");
    if (connected)
        tip += QLatin1Char('\n') + qtr("MCP client connected: %1 (permission: %2)")
                                       .arg(m_mcpClientName.isEmpty() ? qtr("unnamed") : m_mcpClientName,
                                            mcpTier() == 0 ? qtr("Read Only") : mcpTier() == 1 ? qtr("Modeling") : qtr("Full"));
    m_aiBadge->setToolTip(tip);
}

bool MainWindow::isFileCommand(const QString& name) const
{
    const QString w = firstWord(name);
    if (w.isEmpty()) return false;
    const Command* c = m_reg.commandByName(w);
    if (!c) return false;
    // Ids under file., and commands that write or read files elsewhere in the menus (SaveACopy, ExportBitmaps,
    // ImportLayout ...); batch 30A: the rule is the core's, so the exported structure names the same permission.
    return dn::isFileCommandName(c->name.toStdString(), c->id.toStdString());
}

std::optional<QJsonObject> MainWindow::mcpGate(const QJsonObject& req, const QString& cmd)
{
    // The connection marked as an MCP client's (the dot on the AI mark while it stays).
    if (QLocalSocket* s = m_control ? m_control->current() : nullptr; s && !s->property("dnMcp").toBool()) {
        s->setProperty("dnMcp", true);
        s->setProperty("dnBridgeTools", req.value(QStringLiteral("bridge_tools")).toInt(0));
        ++m_mcpClients;
        m_mcpClientName = req.value(QStringLiteral("client")).toString();
        say(qtr("An MCP client connected: %1 (permission: %2).").arg(m_mcpClientName.isEmpty() ? qtr("unnamed") : m_mcpClientName, tierName(mcpTier())));
        connect(s, &QLocalSocket::disconnected, this, [this] {
            m_mcpClients = std::max(0, m_mcpClients - 1);
            updateAiBadgeMcp();
        });
        updateAiBadgeMcp();
    }
    const int tier = mcpTier();
    // Batch 31A (docs/commands/ai_native_plan_check.md): while a plan previews, a step that needs the user is not run.
    if (auto needs = mcpPlanNeedsUser(req, cmd)) return needs;
    if (cmd == u"export") return mcpExportGate(req, tier);  // card 71A: writes a file (Full, asked once; MainWindowExport.cpp)
    if (cmd == u"render_window") return mcpRenderWindowGate(req, tier);  // card THREE-RENDER: looks (Read), set_scene (Modeling), files (Full)
    if (cmd == u"assets") {  // card 71E: list / find read; place / save change the model or the user's library (Modeling)
        const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("list"));
        if (op == u"list" || op == u"find" || (tier >= 1 && op != u"remove") || tier >= 2) return std::nullopt;
        if (op == u"remove")  // card 77K: taking an asset out of the user's library is theirs to allow (Full)
            return mcpFail(QStringLiteral("assets op=remove takes an asset out of your own library: it needs the Full permission (the user can change it in Sophicfire: Tools > MCP Permissions), or the user removes it in the Asset Library (right click on it)."));
        return mcpFail(QStringLiteral("assets op=%1 changes the model or your asset library: Sophicfire gives this MCP client Read Only permission (the user can change it in Sophicfire: Tools > MCP Permissions).").arg(op));
    }
    if (cmd == u"read_music") return mcpMusicGate(req, tier);  // card 64A: a file read needs Full; the model's scores are read freely
    // Card PAUSEAI (MainWindowPausedAi.cpp): domains paused for AI clients (core/PausedDomains.h) refused first.
    if (auto refused = pausedRequestRefusal(req, cmd)) return refused;
    // Card CODEGEN (MainWindowGenerators.cpp): RunGenerator lines: a new run needs Full, a re-run of a trusted one Modeling.
    if (auto refused = generatorGate(req, cmd, tier)) return refused;
    // Batch 27D: the node editor, node guides and scripts have their own rules (MainWindowMcpNodes.cpp).
    bool nodesOwn = false;
    if (auto verdict = mcpNodesGate(req, cmd, tier, nodesOwn); nodesOwn) return verdict;
    const bool reading = mcpReadOnlyRequest(cmd) ||
                         (cmd == u"view" && req.value(QStringLiteral("action")).toString() == u"camera" && !cameraRequestSets(req)) ||
                         (cmd == u"namedview" && req.value(QStringLiteral("name")).toString().isEmpty() && !req.value(QStringLiteral("save")).toBool()) ||
                         (cmd == u"callouts" && req.value(QStringLiteral("op")).toString(QStringLiteral("list")) == u"list") ||  // card 39I
                         (cmd == u"schedule" && req.value(QStringLiteral("op")).toString(QStringLiteral("read")) == u"read") ||  // card 51B
                         (cmd == u"drawings" && (req.value(QStringLiteral("op")).toString(QStringLiteral("list")) == u"list" ||  // card 57E
                                                 (req.value(QStringLiteral("op")).toString() == u"draw" && !req.value(QStringLiteral("place")).toBool() &&
                                                  !req.value(QStringLiteral("layout")).toBool()))) ||
                         (cmd == u"modifiers" && (req.value(QStringLiteral("op")).toString(QStringLiteral("list")) == u"list" ||  // card 62A
                                                  req.value(QStringLiteral("op")).toString() == u"types" ||
                                                  req.value(QStringLiteral("op")).toString() == u"cutters")) ||  // card DCUT-LIST
                         (cmd == u"params" && req.value(QStringLiteral("op")).toString(QStringLiteral("list")) == u"list") ||  // card 62C
                         (cmd == u"explore" && req.value(QStringLiteral("op")).toString(QStringLiteral("list")) == u"list") ||  // card 72C
                         (cmd == u"design_loop" && req.value(QStringLiteral("export")).toString().isEmpty() &&  // batch 55: measure, draw
                          req.value(QStringLiteral("op")).toString() != u"record" && req.value(QStringLiteral("op")).toString() != u"note") ||
                         (cmd == u"cloth" && (req.value(QStringLiteral("op")).toString(QStringLiteral("list")) == u"list" ||  // card 63A
                                              req.value(QStringLiteral("op")).toString() == u"status")) ||                 // card 63B
                         (cmd == u"constraints" && req.value(QStringLiteral("op")).toString(QStringLiteral("list_kept")) == u"list_kept") ||
                         (cmd == u"adjust_last" && req.value(QStringLiteral("options")).toObject().isEmpty()) ||  // card 71C: the values
                         (cmd == u"cloners" && (req.value(QStringLiteral("op")).toString(QStringLiteral("list")) == u"list" ||  // card 62E
                                                req.value(QStringLiteral("op")).toString() == u"modes" || req.value(QStringLiteral("op")).toString() == u"clones")) ||
                         (cmd == u"fields" && (req.value(QStringLiteral("op")).toString(QStringLiteral("list")) == u"list" ||  // card 62D
                                               req.value(QStringLiteral("op")).toString() == u"kinds" || req.value(QStringLiteral("op")).toString() == u"sample")) ||
                         (cmd == u"options" && (req.value(QStringLiteral("op")).toString(QStringLiteral("list")) == u"list" ||    // card 51C
                                                req.value(QStringLiteral("op")).toString() == u"table" || req.value(QStringLiteral("op")).toString() == u"image") &&
                          req.value(QStringLiteral("export")).toString().isEmpty()) ||
                         (cmd == u"struct_system" && req.value(QStringLiteral("path")).toString().isEmpty() &&                // card 52E
                          req.value(QStringLiteral("op")).toString(QStringLiteral("suggest")) != u"layout" &&
                          !(req.value(QStringLiteral("op")).toString() == u"compare" && req.value(QStringLiteral("draw")).toBool())) ||
                         (cmd == u"storyboard" && req.value(QStringLiteral("op")).toString(QStringLiteral("get")) == u"get") ||   // card 39X2
                         (cmd == u"diagram" && req.value(QStringLiteral("op")).toString(QStringLiteral("draw")) == u"draw" &&      // card 41C
                          req.value(QStringLiteral("export")).toString().isEmpty()) ||
                         (cmd == u"diagram" && req.value(QStringLiteral("op")).toString() == u"analysis" &&                       // card 41F
                          req.value(QStringLiteral("export")).toString().isEmpty() && !req.value(QStringLiteral("open_nodes")).toBool()) ||
                         (cmd == u"diagram" && req.value(QStringLiteral("op")).toString() == u"view" &&                           // card 51D
                          (req.value(QStringLiteral("action")).toString(QStringLiteral("list")) == u"list" ||
                           req.value(QStringLiteral("action")).toString() == u"draw")) ||
                         (cmd == u"style_sheet" && req.value(QStringLiteral("export")).toString().isEmpty()) ||                   // card 49F
                         (cmd == u"style_write" && req.value(QStringLiteral("list")).toBool()) ||
                         (cmd == u"style_image" && !req.value(QStringLiteral("keep")).toBool()) ||
                         (cmd == u"form_image" && !req.value(QStringLiteral("keep")).toBool() && !req.value(QStringLiteral("storyboard")).toBool()) ||  // card 61D
                         cmd == u"vehicle_image";  // card 67E: reference_image op=vehicle (build=true runs its line as run_command)
    const bool modeling = cmd == u"run" || cmd == u"type" || cmd == u"key" || cmd == u"view" || cmd == u"select" || cmd == u"namedview" ||
                          cmd == u"parts" || cmd == u"part" || cmd == u"push_face" ||  // batch 27A: faces and edges by index
                          cmd == u"give_object" ||                                      // batch 28A: an object by id
                          cmd == u"plan" ||                                             // batch 31A: a plan's start and end
                          cmd == u"name_object" || cmd == u"history_value" ||           // batch 32C
                          cmd == u"subd" ||                                             // card 34C
                          cmd == u"arch" ||                                              // card 35B
                          cmd == u"reference" ||                                        // cards 35L-0 / 35L-A
                          cmd == u"code" ||                                             // card 37F: run_code (sandboxed)
                          cmd == u"callouts" ||                                         // card 39I: add, update, reply, delete, select
                          cmd == u"storyboard" ||                                       // card 39X2: write, set_state, frame_done
                          cmd == u"schedule" ||                                         // card 51B: set (targets, site), export
                          cmd == u"drawings" ||                                         // card 57E: drawings and sheets (undoable), export
                          cmd == u"options" ||                                          // card 51C: design options (accept deletes, undoable)
                          cmd == u"modifiers" ||                                        // card 62A: modifier stacks (undoable)
                          cmd == u"params" || cmd == u"constraints" ||                  // card 62C: parameters, kept relations (undoable)
                          cmd == u"fields" ||                                           // card 62D: field objects, masks (undoable)
                          cmd == u"cloners" ||                                          // card 62E: cloners (undoable)
                          cmd == u"adjust_last" ||                                      // card 71C: the last step run again (undoable)
                          cmd == u"explore" ||                                          // card 72C: explore runs, picks, restores (undoable)
                          cmd == u"design_loop" ||                                      // batch 55: the record, option notes, export
                          cmd == u"cloth" ||                                            // card 63A: pattern pieces and seams (undoable)
                          cmd == u"struct_system" ||                                    // card 52E: structure layout, compare draw, diagram path
                          cmd == u"diagram" ||                                          // card 41C: roles, sequence, step_done, export
                          cmd == u"form_style" ||                                       // card 61A: intent op=form_style
                          cmd == u"style_write" || cmd == u"style_sheet" ||             // card 49F: write_style, compare_styles export=,
                          cmd == u"style_image" ||                                      //   reference_image op=style keep=true
                          cmd == u"design_move" ||                                      // card 74B: apply_move (one undo step)
                          cmd == u"form_image";                                         // card 61D: reference_image op=form_style keep=true
    if (!reading && !modeling) return mcpFail(QStringLiteral("%1 is not offered through MCP.").arg(cmd));
    if (!reading && tier < 1)
        return mcpFail(QStringLiteral("That changes the model: Sophicfire gives this MCP client Read Only permission (the user can change it in Sophicfire: Tools > MCP Permissions)."));
    // File commands: Full only; those that write files are asked about each time.
    QStringList lines;
    if (cmd == u"run") lines = req.value(QStringLiteral("text")).toString().split(QLatin1Char('\n'));
    else if (cmd == u"type" && !m_runner.active()) lines = {req.value(QStringLiteral("text")).toString()};
    for (const QString& line : lines) {
        // Card 75B (L67): a node tool with Python script nodes runs that Python: Full, as a script node's code (op=script);
        // the tool itself asks the user before code not yet allowed runs.
        if (const dn::nodetools::NodeTool* t = dn::nodetools::findTool(firstWord(line).toStdString()); t && tier < 2 && dn::nodetools::hasPython(*t))
            return mcpFail(QStringLiteral("%1 is a node tool with Python script nodes (their code runs with the user's rights): Sophicfire gives this "
                                          "MCP client %2 permission; it needs Full (the user can change it in Sophicfire: Tools > MCP Permissions).")
                               .arg(QString::fromStdString(t->command), tierName(tier)));
        if (!isFileCommand(line)) continue;
        const QString name = firstWord(line);
        if (tier < 2)
            return mcpFail(QStringLiteral("%1 works with files: Sophicfire gives this MCP client %2 permission; it needs Full (the user can change it in Sophicfire: Tools > MCP Permissions).")
                               .arg(name, tierName(tier)));
        // Card 39K-bug: Save / SaveAs that would open the save window (no path given; Save of an untitled model) is not
        // run for an MCP client: nobody may be at this DNURBS to answer the window, and the call would wait on it.
        if (QString bare = name; [&] {
                while (!bare.isEmpty() && (bare.front() == u'-' || bare.front() == u'_')) bare.remove(0, 1);
                const bool saveAs = bare.compare(QStringLiteral("SaveAs"), Qt::CaseInsensitive) == 0;
                const bool save = bare.compare(QStringLiteral("Save"), Qt::CaseInsensitive) == 0;
                return (saveAs || (save && m_path.isEmpty())) && line.trimmed().section(u' ', 1).trimmed().isEmpty();
            }())
            return mcpFail(QStringLiteral("%1 with no path would open the save window, which an MCP client cannot answer: give the file's whole "
                                          "path on the line (%1 /folder/model.3dm), and it is saved there with no window.").arg(name));
        // Card N-D (docs/commands/node_editor_gh.md): at Full, a command that only reads a file into the model (Open,
        // Import, Insert ...) runs without asking: the user gave Full for that. Ones that write files are still asked.
        if (const Command* c = m_reg.commandByName(name); c && dn::fileCommandOnlyReads(c->name.toStdString())) {
            // 2026-12-24 (docs/commands/feedback_0_4_0.md): a headless Sophicfire started with --files reads only there
            // (and in --read-files): Import of a file anywhere on the machine ran, while save_as outside was refused.
            // Several people on one machine must not read each other's files. With no --files it reads as before.
            if (headless() && m_headlessSetup.filesGiven && !headlessAllows(line.trimmed(), QString(), true)) {
                m_mcpFileAsk = QStringLiteral("not read (outside the folders this headless Sophicfire was started with): %1").arg(line.trimmed());
                return mcpFail(headlessReadRefusedText());
            }
            m_mcpFileAsk = QStringLiteral("run without asking (Full permission; it only reads a file): %1").arg(line.trimmed());
            say(qtr("[AI] %1 reads a file: run without asking (Full permission).").arg(line.trimmed()));
            continue;
        }
        // The client waits while the user decides (not answered early as other windows are). Batch 30B: asked with mcpAsk
        // (a DNURBS window waited for by the clock), as scripts are: QMessageBox::question's exec() stayed blocked when the
        // answer came through the control channel, so an eval run could not allow a file command.
        // Batch 31C (docs/commands/ai_native_plan_check.md): the client is answered at once that DNURBS waits for the
        // user (it was left with no answer until the user chose); what the user chose, and the run, show in `state`
        // (file_command, last_run). The question is still asked the same way.
        // 2026-12-24 (docs/commands/feedback_0_4_0.md): the files it writes (Save alone: the model's own file); in a
        // folder the user allowed for this session nothing is asked, so the client is not told to wait either.
        QStringList writes = askedPaths(line.trimmed(), QString());
        if (writes.isEmpty() && !m_path.isEmpty() && line.trimmed().section(u' ', 1).trimmed().isEmpty()) {
            QString bare = name;
            while (!bare.isEmpty() && (bare.front() == u'-' || bare.front() == u'_')) bare.remove(0, 1);
            if (bare.compare(QStringLiteral("Save"), Qt::CaseInsensitive) == 0) writes << m_path;
        }
        const bool asks = !mcpWriteFree(writes);
        m_mcpFileAsk = QStringLiteral("waiting for the user to allow in Sophicfire: %1").arg(line.trimmed());
        if (m_control && !headless() && asks && (cmd == u"run" || cmd == u"type"))  // card 60D: headless answers at once
            m_control->answerNow({{"ok", true},
                                  {"waiting_for_user",
                                   QStringLiteral("Sophicfire is asking the user to allow %1 (a file command); nothing has run yet. Wait for "
                                                  "the user: get_state shows file_command (allowed or not) and, once it has run, last_run.")
                                       .arg(line.trimmed())},
                                  {"running", QString()},
                                  {"prompt", QString()}});
        const bool allowed = mcpAskWrite(qtr("AI wants to use a file command"),
                                         qtr("An AI client connected through MCP wants to run:\n\n%1\n\nAllow it?").arg(line.trimmed()), QString(),
                                         line.trimmed(), writes);
        if (allowed) m_mcpFileAsk = (asks ? QStringLiteral("the user allowed: %1") : QStringLiteral("not asked (the folder is allowed for this session): %1")).arg(line.trimmed()) +
                                       (asks && !m_mcpWriteNote.isEmpty() ? QStringLiteral(" (%1)").arg(m_mcpWriteNote) : QString());
        else if (m_mcpAskTimedOut)  // card N-A: nobody answered (a test instance's ai/askSeconds)
            m_mcpFileAsk = QStringLiteral("nobody answered within %1 s, not allowed (the user must confirm it in Sophicfire): %2").arg(m_mcpAskTimedOut).arg(line.trimmed());
        else m_mcpFileAsk = QStringLiteral("the user did not allow: %1").arg(line.trimmed());
        if (!allowed) return mcpFail(mcpRefused(QStringLiteral("The user did not allow %1.").arg(name)));
    }
    return std::nullopt;
}

namespace {

// Card 53E: the registry's Chinese names (registry/i18n/zh_CN.json, from data/i18n/names_zh_CN.json), whatever the
// interface's language, so find_commands finds 柱 or 幕墙.
std::string chineseName(const QString& english)
{
    static const QHash<QString, QString> names = [] {
        QHash<QString, QString> h;
        QFile f(QStringLiteral(":/registry/i18n/zh_CN.json"));
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            for (auto it = o.begin(); it != o.end(); ++it) h.insert(it.key(), it.value().toString());
        }
        return h;
    }();
    const auto it = names.constFind(english);
    return it != names.cend() ? it->toStdString() : std::string();
}

}  // namespace

QJsonObject MainWindow::mcpRequest(const QJsonObject& req, const QString& cmd)
{
    if (cmd == u"hello") return {{"ok", true}, {"permission", tierName(mcpTier())}};
    if (cmd == u"commands") {
        // Batch 28A (docs/commands/mcp_ai_followups.md): each word scores where it is found (name, label, the guide's
        // one line, menu, id), best first; a command no word reaches is not listed (core/CommandSearch.h).
        const QString q = req.value(QStringLiteral("query")).toString().trimmed();
        const int limit = std::clamp(req.value(QStringLiteral("limit")).toInt(30), 1, 300);
        const QList<Command> all = m_reg.commands();
        std::vector<const Command*> listed;
        std::vector<dn::CommandSearchEntry> entries;
        for (const Command& c : all) {
            if (c.status == CommandStatus::Skip || c.status == CommandStatus::Planned) continue;
            if (aiOrigin() && dn::paused::commandPaused(c.name.toStdString())) continue;  // card PAUSEAI: not found by an AI client
            const dn::CommandGuide* g = dn::findCommandGuide(c.name.toStdString());
            entries.push_back({c.name.toStdString(), c.id.toStdString(), m_reg.commandLabel(c.id).toStdString(),
                               m_reg.commandMenuPath(c.id).join(QLatin1Char(' ')).toStdString(), g ? g->what : std::string(), g != nullptr,
                               c.status == CommandStatus::Done});
            // Batch 30A: the words of its exported structure (prompts, what they want, options and values) count too.
            if (const dn::CommandSchema* sc = builtSchema(c.name)) entries.back().structure = dn::commandSchemaWords(*sc);
            entries.back().zh = chineseName(c.name) + "\n" + chineseName(m_reg.commandLabel(c.id));  // card 53E
            listed.push_back(&c);
        }
        // Batch 31C (docs/commands/ai_native_plan_check.md): commands with a guide but no place in the menus (-Layer:
        // locking, colouring layers from the command line) are found too.
        static std::deque<Command> guideOnly;
        if (guideOnly.empty())
            for (const dn::CommandGuide& g : dn::commandGuides()) {
                bool known = false;
                for (const Command& c : all) known = known || c.name.compare(QString::fromStdString(g.name), Qt::CaseInsensitive) == 0;
                if (!known) guideOnly.push_back({QString(), QString::fromStdString(g.name), CommandStatus::Done, false});
            }
        for (const Command& c : guideOnly) {
            if (aiOrigin() && dn::paused::commandPaused(c.name.toStdString())) continue;  // card PAUSEAI
            const dn::CommandGuide* g = dn::findCommandGuide(c.name.toStdString());
            entries.push_back({c.name.toStdString(), std::string(), std::string(), std::string(), g ? g->what : std::string(), true, true});
            if (const dn::CommandSchema* sc = builtSchema(c.name)) entries.back().structure = dn::commandSchemaWords(*sc);
            listed.push_back(&c);
        }
        // Card 71F: node tools (made while the program runs; not in the registry): their names in both languages, what
        // they do, their inputs.
        std::deque<Command> toolsListed;
        for (const dn::nodetools::NodeTool& t : dn::nodetools::tools()) {
            toolsListed.push_back({QStringLiteral("nodetool.") + QString::fromStdString(t.command).toLower(), QString::fromStdString(t.command),
                                   CommandStatus::Done, false});
            const dn::CommandGuide g = dn::nodetools::guideOf(t);
            entries.push_back({t.command, "nodetool." + t.command, t.name + " " + t.nameZh, std::string("node tool"),
                               g.what + " " + t.descriptionZh, true, true});
            entries.back().structure = dn::commandSchemaWords(dn::nodetools::schemaOf(t));
            entries.back().zh = t.nameZh + "\n" + t.descriptionZh;  // card 53E
            listed.push_back(&toolsListed.back());
        }
        const std::vector<size_t> found = dn::searchCommands(entries, q.toStdString());
        struct Hit {
            const Command* c;
        };
        std::vector<Hit> hits;
        for (size_t i : found) hits.push_back({listed[i]});
        QJsonArray out;
        for (size_t i = 0; i < hits.size() && int(i) < limit; ++i) {
            const Command* c = hits[i].c;
            // Batch 26B (docs/commands/mcp_knowledge.md): its guide's one line, and whether describe_command has one.
            const dn::CommandGuide* g = dn::findCommandGuide(c->name.toStdString());
            // Batch 31C (docs/commands/ai_native_plan_check.md): a command in several menus is shown under the one that
            // fits what it makes: Pipe (a polysurface) under Solid, not under SubD where the menus also list it.
            QStringList menu = m_reg.commandMenuPath(c->id);
            if (const QList<QStringList> paths = m_reg.commandMenuPaths(c->id); paths.size() > 1 && g) {
                const QString makes = QString::fromStdString(g->makes).toLower();
                for (const QStringList& p : paths)
                    if (!p.isEmpty() && (p.front() != u"SubD") == !makes.contains(QStringLiteral("subd"))) {
                        menu = p;
                        break;
                    }
            }
            QJsonObject e{{"name", c->name},
                          {"id", c->id},
                          {"label", m_reg.commandLabel(c->id)},
                          {"menu", menu.join(QStringLiteral(" > "))},
                          {"files", isFileCommand(c->name)}};
            if (g) e["what"] = QString::fromStdString(g->what);
            e["guide"] = g != nullptr;
            if (const dn::nodetools::NodeTool* t = dn::nodetools::findTool(c->name.toStdString()); t && c->id.startsWith(QStringLiteral("nodetool."))) {
                // Card 71F: a node tool.
                const dn::CommandGuide tg = dn::nodetools::guideOf(*t);
                e["label"] = QString::fromStdString(t->name.empty() ? t->command : t->name) +
                             (t->nameZh.empty() ? QString() : QStringLiteral(" / ") + QString::fromStdString(t->nameZh));
                e["menu"] = QStringLiteral("node tool");
                e["what"] = QString::fromStdString(tg.what);
                e["guide"] = true;
                e["selection"] = t->geometryInputs().empty() ? QStringLiteral("none") : QStringLiteral("selection or asks");
                e["example"] = QString::fromStdString(tg.example);
                out.append(e);
                continue;
            }
            // Batch 30A: how it takes objects and its first prompt, from its exported structure.
            if (const dn::CommandSchema* sc = builtSchema(c->name)) {
                e["selection"] = QString::fromStdString(sc->selection);
                if (!sc->steps.empty()) e["first_prompt"] = QString::fromStdString(sc->steps.front().prompt);
            }
            out.append(e);
        }
        return {{"ok", true}, {"commands", out}, {"found", int(hits.size())}};
    }
    if (cmd == u"describe") {
        // Batch 26B (docs/commands/mcp_knowledge.md): a command's guide, or which card tells about it.
        // Batch 30A (docs/commands/ai_native_schema.md): its structure first (every command has one), then the guide.
        QString name = req.value(QStringLiteral("name")).toString().trimmed();
        if (name.isEmpty()) return {{"ok", false}, {"error", QStringLiteral("describe: no command name.")}};
        if (aiOrigin() && dn::paused::commandPaused(name.toStdString()))  // card PAUSEAI
            return {{"ok", false}, {"error", QString::fromStdString(dn::paused::commandMessage(name.toStdString())) + u'.'}, {"paused", true}};
        // Card 71F: a node tool: its structure and guide from its inputs.
        if (const dn::nodetools::NodeTool* t = dn::nodetools::findTool(name.toStdString())) {
            QJsonObject d{{"ok", true},
                          {"name", QString::fromStdString(t->command)},
                          {"structure", QString::fromStdString(dn::commandSchemaJson(dn::nodetools::schemaOf(*t), 1))},
                          {"guide", QString::fromStdString(dn::commandGuideJson(dn::nodetools::guideOf(*t)))},
                          {"note", QStringLiteral("%1 is a node tool: a node graph saved as a command (in your asset library, kind node_tool). Its "
                                                  "inputs:\n%2")
                                       .arg(QString::fromStdString(t->command), QString::fromStdString(dn::nodetools::describe(*t)))}};
            // Card TOOL-IF: what its answer reports after each run.
            QJsonArray reports;
            for (const dn::nodetools::ToolOutput& u : t->outputs) {
                QJsonObject o{{"name", QString::fromStdString(u.name)}};
                if (!u.help.empty()) o["help"] = QString::fromStdString(u.help);
                reports.append(o);
            }
            if (!reports.isEmpty()) d["reports"] = reports;
            return d;
        }
        const Command* c = nullptr;
        const QList<Command> all = m_reg.commands();
        for (const Command& k : all)
            if (k.name.compare(name, Qt::CaseInsensitive) == 0 || k.id == name) c = &k;
        // Batch 32A: an object kind get_scene shows that is not a command's name points to the command that makes it.
        QString kindNote;
        if (!c && !dn::findCommandGuide(name.toStdString())) {
            static const QList<std::pair<QString, QString>> kinds = {{QStringLiteral("DimLinear"), QStringLiteral("Dim")},
                                                                     {QStringLiteral("DimRotated"), QStringLiteral("Dim")},
                                                                     {QStringLiteral("DimRadial"), QStringLiteral("DimRadius")},
                                                                     {QStringLiteral("DimAngular"), QStringLiteral("DimAngle")}};
            for (const auto& [kind, command] : kinds)
                if (kind.compare(name, Qt::CaseInsensitive) == 0) {
                    kindNote = QStringLiteral("%1 is the kind of object get_scene shows; the command that makes it is %2 (described here).").arg(kind, command);
                    name = command;
                    for (const Command& k : all)
                        if (k.name.compare(name, Qt::CaseInsensitive) == 0) c = &k;
                }
        }
        const dn::CommandGuide* g = dn::findCommandGuide(name.toStdString());
        if (!g && c) g = dn::findCommandGuide(c->name.toStdString());
        if ((!c || c->status == CommandStatus::Skip || c->status == CommandStatus::Planned) && !g)
            return {{"ok", false}, {"no_such_command", true}, {"error", QStringLiteral("No command named %1 (find_commands looks names up).").arg(name)}};
        const dn::CommandSchema* sc = builtSchema(c ? c->name : name);
        if (g) {
            QJsonObject o{{"ok", true}, {"guide", QString::fromStdString(dn::commandGuideJson(*g))}};  // as text: fields in the guide's order
            if (sc) o["structure"] = QString::fromStdString(dn::commandSchemaJson(*sc, 1));
            if (!kindNote.isEmpty()) o["note"] = kindNote;
            return o;
        }
        static const std::vector<dn::HelpCard> cards = [] {
            std::vector<dn::HelpCard> v;
            QDirIterator it(QStringLiteral(":/docs/commands"), {QStringLiteral("*.md")}, QDir::Files);
            while (it.hasNext()) {
                QFile f(it.next());
                if (f.open(QIODevice::ReadOnly)) v.push_back(dn::helpCardOf(QFileInfo(f).fileName().toStdString(), f.readAll().toStdString()));
            }
            return v;
        }();
        const dn::HelpCard* card = dn::cardForCommand(cards, c->name.toStdString());
        if (!card) card = dn::cardForCommand(cards, c->id.toStdString());
        QJsonObject o{{"ok", true}, {"name", c->name}, {"id", c->id}, {"guide", QJsonValue()}};
        if (sc) o["structure"] = QString::fromStdString(dn::commandSchemaJson(*sc, 1));
        o["message"] = card ? QStringLiteral("No hand-written guide for %1 (the structure above is complete). Its card docs/commands/%2 (%3) "
                                             "describes it in Chinese, for people; CommandHelp %1 shows it in Sophicfire.")
                                  .arg(c->name, QString::fromStdString(card->file), QString::fromStdString(card->title))
                            : QStringLiteral("No hand-written guide for %1 (the structure above is complete).").arg(c->name);
        if (card) o["card"] = QString::fromStdString(card->file);
        if (!kindNote.isEmpty()) o["note"] = kindNote;
        return o;
    }
    if (cmd == u"markup") {
        // The newest marked-up problem: its notes, and the marked picture as PNG.
        const QDir root(markupFolder());
        const QStringList dirs = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        if (dirs.isEmpty()) return mcpFail(QStringLiteral("No marked-up problems yet (Markup saves them to %1).").arg(root.path()));
        const QDir last(root.filePath(dirs.last()));
        QJsonObject o{{"ok", true}, {"folder", last.path()}};
        QFile notes(last.filePath(QStringLiteral("说明.md")));  // i18n: not shown
        if (notes.open(QIODevice::ReadOnly)) o["notes"] = QString::fromUtf8(notes.readAll());
        QFile png(last.filePath(QStringLiteral("标注.png")));  // i18n: not shown
        if (png.open(QIODevice::ReadOnly)) o["png"] = QString::fromLatin1(png.readAll().toBase64());
        return o;
    }
    if (cmd == u"select") {
        // Objects by id: "set" (only these), "add", "remove", or "none".
        QString mode = req.value(QStringLiteral("mode")).toString(QStringLiteral("set"));
        // Card 58G (item 25): ids "none" is mode none (the surfaces topic's example wrote it so).
        if (req.value(QStringLiteral("ids")).toString().trimmed().compare(QStringLiteral("none"), Qt::CaseInsensitive) == 0) mode = QStringLiteral("none");
        std::vector<dn::ObjectId> ids;
        QJsonArray refused;  // batch 30C: the ids not selected, and why (a locked object answered "selected" before)
        auto refuse = [&](qint64 id, const QString& why) { refused.append(QJsonObject{{"id", id}, {"why", why}}); };
        // Batch 33C: ids "all" (every object a click could pick), one id as a number; anything else not a list is refused
        // (it was ignored before: "selected 0" with no word why).
        const QJsonValue idsValue = req.value(QStringLiteral("ids"));
        QJsonArray idList = idsValue.toArray();
        if (mode == u"none") {
            idList = QJsonArray();
        } else if (idsValue.isString() && idsValue.toString().trimmed().compare(QStringLiteral("all"), Qt::CaseInsensitive) == 0) {
            for (const dn::Object& o : m_doc.objects())
                if (m_doc.isSelectable(o)) idList.append(qint64(o.id));
        } else if (idsValue.isDouble()) {
            idList.append(idsValue);
        } else if (!idsValue.isUndefined() && !idsValue.isNull() && !idsValue.isArray()) {
            return mcpFail(QStringLiteral("select: ids is a list of object ids (get_scene) or \"all\"; %1 is neither.")
                               .arg(QString::fromUtf8(QJsonDocument(QJsonArray{idsValue}).toJson(QJsonDocument::Compact)).mid(1).chopped(1)));
        }
        // Batch 32C (docs/commands/ai_native_features.md): by name (the whole name, any case) and tag as well.
        if (req.contains(QStringLiteral("name")) || req.contains(QStringLiteral("tag")) || req.contains(QStringLiteral("tags"))) {
            QJsonObject fq{{"name", req.value(QStringLiteral("name"))}, {"exact", true}, {"tag", req.value(QStringLiteral("tag"))},
                           {"tags", req.value(QStringLiteral("tags"))}};
            const std::vector<dn::FoundObject> found = dn::findObjects(m_doc, findQueryOf(fq));
            if (found.empty())
                return mcpFail(QStringLiteral("select: no object named or tagged so (find_objects searches by parts of names; get_scene lists names and tags)."));
            for (const dn::FoundObject& f : found) idList.append(qint64(f.id));
        }
        for (const auto& v : idList) {
            const dn::ObjectId id = dn::ObjectId(v.toDouble());
            const dn::Object* o = m_doc.find(id);
            if (!o) {
                refuse(qint64(id), QStringLiteral("no object with this id (get_scene lists them)"));
                continue;
            }
            if (mode == u"set" || mode == u"add") {
                // Only what a click could pick (docs/commands/ai_native_schema.md, 30C): not hidden or locked, its layer on
                // and unlocked; while ShowSelected / UnlockSelected wait, the hidden (locked) ones (cards 39M2a / 39M2c,
                // notSelectableWhy).
                if (const std::string why = dn::notSelectableWhy(m_doc, *o); !why.empty()) {
                    refuse(qint64(id), QString::fromStdString(why));
                    continue;
                }
            }
            ids.push_back(id);
        }
        std::vector<dn::ObjectId> sel = mode == u"set" || mode == u"none" ? std::vector<dn::ObjectId>{} : m_doc.selected();
        if (mode == u"remove")
            std::erase_if(sel, [&](dn::ObjectId id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); });
        else if (mode != u"none")
            for (dn::ObjectId id : ids)
                if (std::find(sel.begin(), sel.end(), id) == sel.end()) sel.push_back(id);
        say(QStringLiteral("[AI] select %1 (%2)").arg(mode).arg(ids.size()));  // i18n: as is (the channel's own lines are English)
        m_doc.setSelection(sel);
        if (mode == u"none") clearPickedParts();  // card 39B2: picked parts too (a SubD's faces, edges, vertices)
        QJsonObject answer{{"ok", true}, {"selected", int(m_doc.selected().size())}};
        if (!refused.isEmpty()) answer["not_selected"] = refused;
        return answer;
    }
    return mcpFail(QStringLiteral("Unknown cmd %1.").arg(cmd));
}
