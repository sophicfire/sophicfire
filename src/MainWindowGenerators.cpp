// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CODEGEN (docs/commands/code_generators.md): code generators kept in the model (core/Generators.h), the window's
// side:
//   - trust: a generator's script runs only when its hash is one this Sophicfire trusts (kept in the settings, never in the
//     model: generators/trusted/<sha256>); anything else (a model from elsewhere, a script changed in the file) is asked
//     about first (headless: nobody to ask, a no), never run silently;
//   - the guard: commands a generator's script plays while an AI client works are held to the paused domains (card
//     PAUSEAI), as the window's own runner is;
//   - MCP: run_code generator=NAME code=... saves one (Full permission) and runs it once; generator=NAME alone shows it;
//     RunGenerator lines: a new run needs Full, a re-run of a trusted generator (RunGenerator Id=, set_history_value on one
//     of its objects) runs at Modeling; set_history_value on a generator's object runs "RunGenerator Id=ID key=value";
//   - the user: RunGenerator alone opens the Generators window (the model's generators, their parameters and runs; Run,
//     Open in Script Editor, Remove); the Script Editor's Save as Generator; Properties shows a selected object's values.
// The answers to MCP clients are English (for the AI client).
#include "MainWindow.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QStackedWidget>
#include <QTextBlock>
#include <QTextCursor>
#include <QToolBar>
#include <QTimer>
#include <QTextBrowser>
#include <QVBoxLayout>

#include "CommandHistoryWindow.h"
#include "GeneratorSliders.h"  // card GENSLIDER
#include "Language.h"
#include "PlaceholderIcon.h"
#include "ViewportWidget.h"
#include "PropertiesPanel.h"
#include "ScriptingPanels.h"
#include "code/CodeHost.h"  // card CODEGEN2: dn.check inside a generator
#include "core/CommandRunner.h"
#include "core/Generators.h"
#include "core/ToolsFiles.h"

QJsonObject mcpCheckOn(const dn::Document& doc, const QJsonObject& req);  // MainWindowControl.cpp

namespace {

namespace gen = dn::gen;

QString q(const std::string& s) { return QString::fromStdString(s); }
QJsonObject failText(const QString& t) { return {{"ok", false}, {"failed", true}, {"text", t}}; }

// Card CODEGEN2: why the person is asked, in their language (the core says it in English, for the AI client).
QString whyAsked(const std::string& why)
{
    if (why == gen::kWhyChanged) return qtr("its script was changed since it was saved (its SHA-256 no longer matches the one kept with it)");
    if (why == gen::kWhyForeign) return qtr("its script was not saved in this Sophicfire (a model from elsewhere): it has not run here yet");
    return q(why);
}

dn::json::Value toJson(const QJsonValue& v)
{
    const QByteArray text = v.isObject() ? QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact)
                            : v.isArray() ? QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact)
                                          : QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    auto parsed = dn::json::parse(text.toStdString());
    if (!parsed) return {};
    if (!v.isObject() && !v.isArray()) return parsed->items.empty() ? dn::json::Value() : parsed->items.front();
    return *parsed;
}

// The RunGenerator words on a line: Name=, Id=, List.
struct LineWords {
    bool isRunGenerator = false, list = false;
    QString name;
    dn::ObjectId id = 0;
};
LineWords lineWords(const QString& line)
{
    LineWords w;
    const std::vector<std::string> words = dn::macroWords(line.trimmed().toStdString());
    if (words.empty()) return w;
    QString first = q(words.front());
    while (!first.isEmpty() && (first.front() == u'-' || first.front() == u'_' || first.front() == u'!' || first.front() == u'\'')) first.remove(0, 1);
    if (first.compare(QStringLiteral("RunGenerator"), Qt::CaseInsensitive) != 0) return w;
    w.isRunGenerator = true;
    for (size_t i = 1; i < words.size(); ++i) {
        const QString x = q(words[i]);
        const int eq = x.indexOf(u'=');
        const QString k = eq < 0 ? x : x.left(eq), v = eq < 0 ? QString() : x.mid(eq + 1);
        if (k.compare(QStringLiteral("List"), Qt::CaseInsensitive) == 0) w.list = true;
        else if (eq < 0 && w.name.isEmpty() && !w.id) w.name = x;
        else if (k.compare(QStringLiteral("Name"), Qt::CaseInsensitive) == 0) w.name = v;
        else if (k.compare(QStringLiteral("Id"), Qt::CaseInsensitive) == 0) w.id = dn::ObjectId(v.toULongLong());
    }
    return w;
}

}  // namespace

void MainWindow::installGenerators()
{
    gen::Trust t;
    t.known = [](const std::string& d) { return QSettings().value(QStringLiteral("generators/trusted/") + q(d)).toBool(); };
    t.remember = [](const std::string& d) { QSettings().setValue(QStringLiteral("generators/trusted/") + q(d), true); };
    t.ask = [this](const gen::Generator& g, const std::string& why) {
        if (headless()) {
            say(qtr("Generator %1 was not run: %2, and nobody is here to allow it (headless).", q(g.name), whyAsked(why)));
            return false;
        }
        QStringList lines = q(g.code).split(u'\n');
        const int total = int(lines.size());
        if (lines.size() > 40) lines = lines.mid(0, 40) << qtr("(and %1 more lines)").arg(total - 40);
        lines << QString() << qtr("SHA-256 of the code: %1").arg(q(gen::digest(g.code)));
        const bool yes = mcpAsk(qtr("Run a code generator?"),
                                qtr("This model holds the code generator %1, and %2. Its JavaScript runs in Sophicfire's sandbox (no files, network or "
                                    "programs) and makes objects in this model. Run it? (A yes is kept for this exact code.)")
                                    .arg(q(g.name), whyAsked(why)),
                                lines.join(u'\n'), QStringLiteral("generator ") + q(g.name));
        say(yes ? qtr("Generator %1: its script was allowed (asked again if the code changes).", q(g.name))
                : qtr("Generator %1: its script was not allowed; nothing was run.", q(g.name)));
        return yes;
    };
    gen::setTrust(std::move(t));
    gen::setGuard([this](const std::string& command) { return pausedForAi(q(command)).toStdString(); });
    dn::code::setGeneratorCheck([](const dn::Document& doc, const QJsonObject& req) { return mcpCheckOn(doc, req); });  // card CODEGEN2
}

// ---- running a RunGenerator line ------------------------------------------------------------------------------------------

QJsonObject MainWindow::runGeneratorLine(const QString& line, bool viaMcp)
{
    if (!m_player) return failText(QStringLiteral("No command player."));
    if (viaMcp) {
        const QJsonObject r = handleControl({{"cmd", "run"}, {"text", line}, {"via", "mcp"}});
        if (!r.value(QStringLiteral("ok")).toBool()) return failText(r.value(QStringLiteral("error")).toString(QStringLiteral("refused")));
    } else {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        playScriptLines(line, QStringLiteral("Generator"));
    }
    const auto& e = m_runner.lastEnded();
    const bool ok = !m_player->playing() && m_player->stoppedAt() == -1 && !e.cancelled &&
                    QString::fromStdString(e.name).compare(QStringLiteral("RunGenerator"), Qt::CaseInsensitive) == 0;
    QString text = q(e.message);
    if (!ok && m_player->stoppedAt() > 0 && text.isEmpty()) text = q(m_player->stopReason());
    if (m_generatorsWindow && m_generatorsWindow->isVisible()) showGeneratorsWindow();
    if (m_propertiesPanel) m_propertiesPanel->refresh();
    return {{"ok", ok}, {"failed", !ok}, {"text", text}};
}

// ---- MCP --------------------------------------------------------------------------------------------------------------------

std::optional<QJsonObject> MainWindow::generatorGate(const QJsonObject& req, const QString& cmd, int tier)
{
    QStringList lines;
    if (cmd == u"run") lines = req.value(QStringLiteral("text")).toString().split(QLatin1Char('\n'));
    else if (cmd == u"type" && !m_runner.active()) lines = {req.value(QStringLiteral("text")).toString()};
    else return std::nullopt;
    const QString full = QStringLiteral("Sophicfire gives this MCP client %1 permission; it needs Full (the user can change it in Sophicfire: Tools > MCP Permissions).")
                             .arg(tier >= 2 ? QStringLiteral("Full") : tier == 1 ? QStringLiteral("Modeling") : QStringLiteral("Read Only"));
    for (const QString& line : lines) {
        const LineWords w = lineWords(line);
        if (!w.isRunGenerator || w.list || (w.name.isEmpty() && !w.id)) continue;
        if (tier >= 2) continue;
        if (w.id) {
            const gen::Store s = gen::readStore(m_doc);
            const gen::Run* r = gen::runOfObject(s, m_doc, w.id);
            const gen::Generator* g = r ? gen::findGenerator(s, r->generator) : nullptr;
            if (!g || gen::trusted(*g)) continue;  // a re-run of a trusted generator: Modeling; none: the command says so
            return QJsonObject{{"ok", false},
                               {"error", QStringLiteral("RunGenerator Id=%1 would run generator %2, whose script %3: %4")
                                             .arg(qulonglong(w.id))
                                             .arg(q(g->name),
                                                  gen::unchanged(*g) ? QStringLiteral("was not saved in this Sophicfire (a model from elsewhere)")
                                                                     : QStringLiteral("was changed since it was saved"),
                                                  full)}};
        }
        return QJsonObject{{"ok", false},
                           {"error", QStringLiteral("RunGenerator Name=%1 starts a code generator's script: %2 A re-run of a run already in the model "
                                                    "(set_history_value on one of its objects, or RunGenerator Id=ID) works at Modeling while its script "
                                                    "is unchanged since it was saved. At Modeling a parametric script does the same job: run_code "
                                                    "code=... params={...} save_as=NAME, then run_code script=NAME params={...} runs it again, replacing "
                                                    "its objects. Nothing was done.")
                                         .arg(w.name, full)}};
    }
    return std::nullopt;
}

std::optional<QJsonObject> MainWindow::generatorHistoryValue(const QJsonObject& req)
{
    const dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
    const gen::Store s = gen::readStore(m_doc);
    const gen::Run* r = gen::runOfObject(s, m_doc, id);
    if (!r) return std::nullopt;
    const gen::Generator* g = gen::findGenerator(s, r->generator);
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", QStringLiteral("set_history_value: ") + why}}; };
    if (!g) return fail(QStringLiteral("object %1's generator %2 is no longer in this model.").arg(qulonglong(id)).arg(q(r->generator)));
    const QString key = req.value(QStringLiteral("key")).toString().trimmed();
    const gen::Param* p = g->param(key.toStdString());
    if (!p) {
        QStringList names;
        for (const gen::Param& x : g->params) names << q(x.name);
        return fail(QStringLiteral("generator %1 has no parameter %2 (its parameters: %3).").arg(q(g->name), key, names.join(QStringLiteral(", "))));
    }
    std::string why, note;
    const auto v = gen::valueOfJson(*p, toJson(req.value(QStringLiteral("value"))), &why, &note);
    if (!v) return fail(q(why) + QStringLiteral("."));
    const QString line = QStringLiteral("RunGenerator Id=%1 %2=%3").arg(qulonglong(id)).arg(q(p->name), q(gen::valueWord(*p, *v)));
    say(QStringLiteral("[AI] set_history_value %1 %2: %3").arg(qulonglong(id)).arg(q(p->name), line));  // i18n: as is
    const QJsonObject out = runGeneratorLine(line, true);
    if (!out.value(QStringLiteral("ok")).toBool()) return fail(out.value(QStringLiteral("text")).toString());
    const gen::Store after = gen::readStore(m_doc);
    const gen::Run* now = gen::runOfObject(after, m_doc, id);
    QJsonObject o{{"ok", true}, {"made_again", now ? int(gen::runObjects(*now, m_doc).size()) : 0}, {"line", line}, {"said", out.value(QStringLiteral("text"))}};
    if (!now) o["warning"] = QStringLiteral("object %1 is gone: the run made a different number of objects (see said)").arg(qulonglong(id));
    return o;
}

QJsonObject MainWindow::mcpGeneratorRequest(const QJsonObject& req)
{
    const QString name = req.value(QStringLiteral("generator")).toString().trimmed();
    const QString code = req.value(QStringLiteral("code")).toString();
    if (code.trimmed().isEmpty()) {
        if (name.isEmpty()) return {{"ok", true}, {"text", q(gen::listText(m_doc))}};
        const std::string t = gen::generatorText(m_doc, name.toStdString());
        if (t.empty()) return failText(QStringLiteral("error: no generator %1 in this model. ").arg(name) + q(gen::listText(m_doc)));
        return {{"ok", true}, {"text", q(t)}};
    }
    if (m_controlViaMcp && mcpTier() < 2)
        return failText(QStringLiteral("error: saving a code generator keeps a script in the model that runs again later: Sophicfire gives this MCP client %1 "
                                       "permission; it needs Full (the user can change it in Sophicfire: Tools > MCP Permissions; ask the user "
                                       "if the generator and its sliders are wanted). At Modeling a parametric script does the same job: run_code "
                                       "code=... params={\"count\": 6} save_as=NAME runs it and keeps it, then run_code script=NAME "
                                       "params={\"count\": 9} runs it again, replacing its objects. Nothing was saved.")
                            .arg(mcpTier() == 1 ? QStringLiteral("Modeling") : QStringLiteral("Read Only")));
    gen::Generator g;
    g.name = name.toStdString();
    g.code = code.toStdString();
    g.about = req.value(QStringLiteral("about")).toString().toStdString();
    if (g.about.empty())  // card 58G (item 10): description= is taken for about= (the word an AI reaches for first)
        g.about = req.value(QStringLiteral("description")).toString().toStdString();
    std::string why;
    const QJsonValue params = req.value(QStringLiteral("params"));
    if (params.isObject() && !params.toObject().isEmpty()) {
        const QJsonObject po = params.toObject();
        for (auto it = po.begin(); it != po.end(); ++it) {
            auto p = gen::paramFromJson(it.key().toStdString(), toJson(it.value()), &why);
            if (!p) return failText(QStringLiteral("error: %1. Nothing was saved.").arg(q(why)));
            g.params.push_back(*p);
        }
    } else {
        g.params = gen::paramsFromComments(g.code, &why);
        if (!why.empty()) return failText(QStringLiteral("error: %1. Nothing was saved.").arg(q(why)));
    }
    if (!gen::saveNoted(m_doc, m_actions.get(), g, &why, "[AI] save generator " + g.name,
                        "generator " + g.name + " saved in the model (its script is kept with it; RunGenerator Name=" + g.name + " runs it)"))
        return failText(QStringLiteral("error: %1. Nothing was saved.").arg(q(why)));
    say(QStringLiteral("[AI] generator %1 saved (%2 parameters)").arg(name).arg(g.params.size()));  // i18n: as is
    QString text = QStringLiteral("Saved generator %1 in the model (%2 parameter(s); kept in the 3dm with its script).").arg(name).arg(g.params.size());
    if (!req.value(QStringLiteral("run")).toBool(true))
        return {{"ok", true}, {"text", text + QStringLiteral(" Run it: run_command \"RunGenerator Name=%1 ...\" (Full), or run_code generator=%1 values={...}.").arg(name)}};
    QString line = QStringLiteral("RunGenerator Name=") + name;
    const QJsonObject values = req.value(QStringLiteral("values")).toObject();
    for (auto it = values.begin(); it != values.end(); ++it) {
        const gen::Param* p = g.param(it.key().toStdString());
        if (!p) return failText(text + QStringLiteral(" Not run: it has no parameter %1.").arg(it.key()));
        std::string w, note;
        const auto v = gen::valueOfJson(*p, toJson(it.value()), &w, &note);
        if (!v) return failText(text + QStringLiteral(" Not run: %1.").arg(q(w)));
        line += QStringLiteral(" %1=%2").arg(it.key(), q(gen::valueWord(*p, *v)));
    }
    const QJsonObject r = runGeneratorLine(line, m_controlViaMcp);
    return {{"ok", true}, {"failed", !r.value(QStringLiteral("ok")).toBool()}, {"text", text + QLatin1Char(' ') + r.value(QStringLiteral("text")).toString()}};
}

// ---- the user's side ------------------------------------------------------------------------------------------------------

bool MainWindow::runGeneratorsCommand(const QString& name)
{
    // Card GENSLIDER: GeneratorSliders brings the Generator Sliders panel forward (it follows the selection).
    if (name.trimmed().compare(QStringLiteral("GeneratorSliders"), Qt::CaseInsensitive) == 0) {
        showGeneratorSlidersPanel();
        say(qtr("GeneratorSliders: the selected generator object's parameters as sliders, switches and boxes (panel column)."));
        return true;
    }
    if (name.trimmed().compare(QStringLiteral("RunGenerator"), Qt::CaseInsensitive) != 0) return false;
    showGeneratorsWindow();
    say(qtr("RunGenerator: the model's code generators. Pick one, type its values and Run; or typed: RunGenerator Name=NAME length=4500 ..."));
    return true;
}

void MainWindow::showGeneratorsWindow()
{
    if (!m_generatorsWindow) {
        auto* w = new QWidget(this, Qt::Tool);
        w->setObjectName(QStringLiteral("GeneratorsWindow"));
        w->setWindowTitle(qtr("Generators"));
        auto* h = new QHBoxLayout(w);
        auto* list = new QListWidget(w);
        list->setObjectName(QStringLiteral("generatorList"));
        list->setMinimumWidth(160);
        h->addWidget(list);
        auto* right = new QVBoxLayout;
        auto* details = new QTextBrowser(w);
        details->setObjectName(QStringLiteral("generatorDetails"));
        right->addWidget(details, 1);
        auto* valuesLabel = new QLabel(qtr("Values (name=value ...):"), w);
        right->addWidget(valuesLabel);
        auto* values = new QLineEdit(w);
        values->setObjectName(QStringLiteral("generatorValues"));
        right->addWidget(values);
        auto* buttons = new QHBoxLayout;
        auto* run = new QPushButton(qtr("Run"), w);
        run->setObjectName(QStringLiteral("generatorRun"));
        auto* edit = new QPushButton(qtr("Open in Script Editor"), w);
        edit->setObjectName(QStringLiteral("generatorEdit"));
        auto* remove = new QPushButton(qtr("Remove"), w);
        remove->setObjectName(QStringLiteral("generatorRemove"));
        // Card GENSLIDER: the generator's latest run selected and its parameters shown as sliders.
        auto* sliders = new QPushButton(qtr("Sliders"), w);
        sliders->setObjectName(QStringLiteral("generatorSliders"));
        sliders->setToolTip(qtr("Select this generator's latest run and show its parameters as sliders (the Generator Sliders panel)"));
        if (PlaceholderIcon::hasArtwork(QStringLiteral("tools.generator_sliders")))
            sliders->setIcon(PlaceholderIcon::forCommand(QStringLiteral("tools.generator_sliders"), QStringLiteral("GeneratorSliders"), true));
        for (QPushButton* b : {run, sliders, edit, remove}) buttons->addWidget(b);
        buttons->addStretch(1);
        right->addLayout(buttons);
        h->addLayout(right, 1);
        w->resize(720, 420);
        auto current = [list] { return list->currentItem() ? list->currentItem()->data(Qt::UserRole).toString() : QString(); };
        connect(list, &QListWidget::currentRowChanged, w, [this, details, values, current] {
            const QString n = current();
            const gen::Store s = gen::readStore(m_doc);
            const gen::Generator* g = gen::findGenerator(s, n.toStdString());
            details->setPlainText(g ? q(gen::generatorText(m_doc, g->name)) : QString());
            QStringList words;
            if (g)
                for (const gen::Param& p : g->params) words << q(p.name + "=" + gen::valueWord(p, p.value));
            values->setText(words.join(u' '));
        });
        connect(run, &QPushButton::clicked, w, [this, values, current] {
            const QString n = current();
            if (n.isEmpty()) return;
            runGeneratorLine(QStringLiteral("RunGenerator Name=%1 %2").arg(n, values->text().trimmed()).trimmed(), false);
        });
        connect(edit, &QPushButton::clicked, w, [this, current] {
            const gen::Store s = gen::readStore(m_doc);
            const gen::Generator* g = gen::findGenerator(s, current().toStdString());
            if (!g) return;
            ScriptEditorWindow* ed = scriptEditor();
            if (!ed) return;
            ed->newScript(ScriptEditorWindow::Language::JavaScript);
            ed->editor()->setPlainText(q(g->code));
            ed->present();
            ed->appendOutput(qtr("Generator %1's script. Change it, then Save as Generator with the same name to keep it (it runs once).", q(g->name)));
        });
        connect(sliders, &QPushButton::clicked, w, [this, current] {
            const gen::Store s = gen::readStore(m_doc);
            for (auto it = s.runs.rbegin(); it != s.runs.rend(); ++it)
                if (q(it->generator) == current()) {
                    const std::vector<dn::ObjectId> ids = gen::runObjects(*it, m_doc);
                    if (!ids.empty() && !m_runner.active()) m_doc.setSelection(ids);
                    break;
                }
            showGeneratorSlidersPanel();
        });
        connect(remove, &QPushButton::clicked, w, [this, current] {
            const QString n = current();
            if (n.isEmpty()) return;
            std::string why;
            if (gen::removeGenerator(m_doc, n.toStdString(), &why, "Remove generator " + n.toStdString())) say(qtr("Generator %1 removed (its objects stay).", n));
            showGeneratorsWindow();
        });
        m_generatorsWindow = w;
    }
    auto* list = m_generatorsWindow->findChild<QListWidget*>(QStringLiteral("generatorList"));
    const QString was = list->currentItem() ? list->currentItem()->data(Qt::UserRole).toString() : QString();
    list->clear();
    const gen::Store s = gen::readStore(m_doc);
    int row = -1;
    for (const gen::Generator& g : s.generators) {
        int runs = 0;
        for (const gen::Run& r : s.runs) runs += r.generator == g.name;
        auto* item = new QListWidgetItem(qtr("%1 (%2 runs)", q(g.name), runs), list);
        item->setData(Qt::UserRole, q(g.name));
        item->setToolTip(q(g.about));
        if (q(g.name) == was) row = list->count() - 1;
    }
    if (list->count()) list->setCurrentRow(row >= 0 ? row : 0);
    else m_generatorsWindow->findChild<QTextBrowser*>(QStringLiteral("generatorDetails"))->setPlainText(q(gen::listText(m_doc)));
    m_generatorsWindow->show();
    m_generatorsWindow->raise();
}

QString MainWindow::saveEditorGenerator(const QString& text, bool& failed)
{
    failed = true;
    std::string why;
    gen::Generator g;
    g.code = text.toStdString();
    g.params = gen::paramsFromComments(g.code, &why);
    if (!why.empty()) return qtr("Not saved: %1.", q(why));
    // Its name: a "// @generator Name" line, else asked.
    QString name;
    for (const QString& l : text.split(u'\n')) {
        const int at = l.indexOf(QStringLiteral("@generator"));
        if (at >= 0 && l.trimmed().startsWith(QStringLiteral("//"))) {
            name = l.mid(at + 10).trimmed().section(u' ', 0, 0);
            break;
        }
    }
    if (name.isEmpty()) {
        bool ok = false;
        name = QInputDialog::getText(this, qtr("Save as Generator"), qtr("The generator's name (letters, digits and _):"), QLineEdit::Normal,
                                     QStringLiteral("Generator1"), &ok)
                   .trimmed();
        if (!ok || name.isEmpty()) return {};
    }
    const QString first = text.trimmed().section(u'\n', 0, 0).trimmed();
    if (first.startsWith(QStringLiteral("//")) && !first.contains(u'@')) g.about = first.mid(2).trimmed().toStdString();
    g.name = name.toStdString();
    if (!gen::saveNoted(m_doc, m_actions.get(), g, &why, "Save generator " + g.name,
                        "generator " + g.name + " saved in the model from the Script Editor (RunGenerator Name=" + g.name + " runs it)"))
        return qtr("Not saved: %1.", q(why));
    const QJsonObject r = runGeneratorLine(QStringLiteral("RunGenerator Name=") + name, false);
    failed = !r.value(QStringLiteral("ok")).toBool();
    return qtr("Saved generator %1 (%2 parameters) in the model.", name, int(g.params.size())) + QLatin1Char('\n') + r.value(QStringLiteral("text")).toString();
}

// ---- card GENSLIDER: the Generator Sliders panel ---------------------------------------------------------------------------

GeneratorSliders::Hooks MainWindow::generatorSliderHooks()
{
    GeneratorSliders::Hooks h;
    h.run = [this](const QString& line) { return runGeneratorLine(line, false).value(QStringLiteral("ok")).toBool(); };
    h.actions = [this] { return m_actions.get(); };
    h.began = [this] {
        m_genDragHistoryBlocks = m_history ? m_history->blockCount() : -1;
        m_genDragHistoryLines = int(m_historyLines.size());
    };
    // A preview taken back: what its run said leaves the command history again (one drag, one answer).
    h.takenBack = [this] {
        if (m_history && m_genDragHistoryBlocks > 0 && m_history->blockCount() > m_genDragHistoryBlocks) {
            QTextCursor c(m_history->document()->findBlockByNumber(m_genDragHistoryBlocks - 1));
            c.movePosition(QTextCursor::EndOfBlock);
            c.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
            c.removeSelectedText();
        }
        if (m_genDragHistoryLines >= 0 && m_historyLines.size() > m_genDragHistoryLines) {
            m_historyLines.resize(m_genDragHistoryLines);
            if (m_historyWindow) m_historyWindow->setLines(m_historyLines);
        }
        actionsWindowMade();
    };
    h.changed = [this] {
        for (auto* v : m_viewports) v->update();
        if (m_generatorsWindow && m_generatorsWindow->isVisible()) showGeneratorsWindow();
    };
    return h;
}

void MainWindow::addGeneratorSlidersPanel(QStackedWidget* stack, QToolBar* strip, QActionGroup* group)
{
    auto* scroll = new QScrollArea(stack);
    scroll->setObjectName(QStringLiteral("genSlidersPage"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* page = new QWidget(scroll);
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(6, 6, 6, 6);
    auto* head = new QLabel(qtr("Generator Sliders"), page);
    QFont f = head->font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() * 1.08);
    head->setFont(f);
    v->addWidget(head);
    m_genSlidersPanel = new GeneratorSliders(m_doc, generatorSliderHooks(), page);
    m_genSlidersPanel->setObjectName(QStringLiteral("genSlidersPanel"));
    v->addWidget(m_genSlidersPanel);
    v->addStretch(1);
    scroll->setWidget(page);
    stack->addWidget(scroll);
    m_genSlidersPage = scroll;
    const QString art = QStringLiteral("tools.generator_sliders");
    QAction* a = strip->addAction(PlaceholderIcon::hasArtwork(art) ? PlaceholderIcon::forCommand(art, QStringLiteral("Generator Sliders"), true)
                                                                   : PlaceholderIcon::make(QStringLiteral("Generator Sliders"), false),
                                  qtr("Generator Sliders"));
    a->setObjectName(QStringLiteral("panelGeneratorSliders"));
    a->setToolTip(qtr("Generator Sliders: the selected generator object's parameters as sliders; a change runs it again in place (GeneratorSliders)"));
    a->setCheckable(true);
    group->addAction(a);
    m_genSlidersAction = a;
    connect(a, &QAction::triggered, this, [this] { showGeneratorSlidersPanel(); });
}

void MainWindow::showGeneratorSlidersPanel()
{
    if (!m_panels || !m_genSlidersPanel) return;
    if (m_balloonPanel && m_panels->currentWidget() == m_balloonPanel) m_balloonPanelPinned = false;
    m_panels->setCurrentWidget(m_genSlidersPage);
    if (m_genSlidersAction) m_genSlidersAction->setChecked(true);
    m_genSlidersPanel->followSelection();
}

void MainWindow::generatorSlidersDocChanged()
{
    if (!m_genSlidersPanel || !m_panels || m_genSlidersQueued || m_loading) return;
    if (!m_genSlidersPanel->isVisible()) return;
    m_genSlidersQueued = true;
    QTimer::singleShot(0, this, [this] {  // once the change is complete (a run changes many objects)
        m_genSlidersQueued = false;
        if (m_genSlidersPanel && m_genSlidersPanel->isVisible()) m_genSlidersPanel->followSelection();
    });
}

// Control cmd genslider_ui (tests and pictures, not offered through MCP): action show (default) brings the panel forward
// and says what it shows; drag {param, values: [...], release: true} drags a slider through the values (each one's run,
// when live, before the next); live_below {seconds}; shot {path, what: panel|window}.
QJsonObject MainWindow::genSliderUiRequest(const QJsonObject& req)
{
    if (!m_genSlidersPanel) return failText(QStringLiteral("no Generator Sliders panel"));
    const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("show"));
    showGeneratorSlidersPanel();
    QJsonObject out{{"ok", true}};
    if (action == u"live_below") {
        m_genSlidersPanel->setLiveBelow(req.value(QStringLiteral("seconds")).toDouble(gen::kLiveBelowSeconds));
    } else if (action == u"drag") {
        const QString param = req.value(QStringLiteral("param")).toString();
        const size_t steps = m_doc.undoCount();
        const size_t lines = m_actions ? m_actions->lines().size() : 0;
        if (!m_genSlidersPanel->beginDrag(param)) return failText(m_genSlidersPanel->statusText());
        QJsonArray shown;
        for (const QJsonValue& v : req.value(QStringLiteral("values")).toArray()) {
            shown.append(m_genSlidersPanel->dragTo(param, v.toDouble()));
            m_genSlidersPanel->pumpNow();
            QApplication::processEvents();
        }
        out["shown"] = shown;
        out["live"] = m_genSlidersPanel->drag().live();
        out["previews_so_far"] = m_genSlidersPanel->drag().previews();
        if (req.value(QStringLiteral("release")).toBool(true)) {
            const gen::Drag::Result r = m_genSlidersPanel->endDrag();
            out["ran"] = r.ran;
            out["run_ok"] = r.ok;
            out["value"] = r.value;
            out["previews"] = r.previews;
            out["undo_steps_added"] = int(m_doc.undoCount() - steps);
            out["action_lines_added"] = m_actions ? int(m_actions->lines().size()) - int(lines) : 0;
        }
    } else if (action == u"shot") {
        const QString path = req.value(QStringLiteral("path")).toString();
        if (path.isEmpty()) return failText(QStringLiteral("give path"));
        QApplication::processEvents();
        const QPixmap pm = req.value(QStringLiteral("what")).toString() == u"window" ? grab() : m_genSlidersPage->grab();
        if (!pm.save(path)) return failText(QStringLiteral("could not save %1").arg(path));
        out["path"] = path;
    }
    out["has_run"] = m_genSlidersPanel->hasRun();
    out["generator"] = m_genSlidersPanel->generatorName();
    out["run"] = m_genSlidersPanel->runId();
    out["object"] = double(m_genSlidersPanel->objectId());
    out["title"] = m_genSlidersPanel->titleText();
    out["status"] = m_genSlidersPanel->statusText();
    out["trusted"] = m_genSlidersPanel->trustedHere();
    out["live"] = m_genSlidersPanel->live();
    out["allow_shown"] = m_genSlidersPanel->allowButton()->isVisibleTo(m_genSlidersPanel);
    return out;
}
