// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 20, scripting_extensions card (docs/commands/scripting_extensions.md): see ScriptingPanels.h.
#include "FloatAboveMain.h"
#include "ScriptingPanels.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QHideEvent>
#include <QRegularExpression>
#include <QSettings>
#include <QTextBrowser>
#include <QUrl>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>

#include "CodeEditor.h"
#include <QPushButton>
#include <QSaveFile>
#include <QSplitter>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "Language.h"
#include "code/CodeCreative.h"  // card 39E: the example sketches

namespace {
QVBoxLayout* column(QWidget* w)
{
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(4);
    return v;
}

QFont mono()
{
    QFont f(QStringLiteral("Menlo"));
    f.setStyleHint(QFont::Monospace);
    return f;
}

QLabel* note(const QString& text, QWidget* parent)
{
    auto* l = new QLabel(text, parent);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}
}  // namespace

// ---------------------------------------------------------------- Script Editor

ScriptEditorWindow::ScriptEditorWindow(Hooks hooks, QWidget* parent) : QWidget(parent, kFloatAboveMain), m_hooks(std::move(hooks))
{
    floatAboveMain(this);  // stays above the main window (FloatAboveMain.h)
    setObjectName(QStringLiteral("scriptEditorWindow"));
    auto* v = column(this);
    v->setContentsMargins(8, 8, 8, 8);
    auto* bar = new QHBoxLayout;
    auto* newB = new QToolButton(this);
    auto* openB = new QToolButton(this);
    auto* saveB = new QToolButton(this);
    auto* saveAsB = new QToolButton(this);
    newB->setText(qtr("New"));
    openB->setText(qtr("Open..."));
    saveB->setText(qtr("Save"));
    saveAsB->setText(qtr("Save As..."));
    for (QToolButton* b : {newB, openB, saveB, saveAsB}) bar->addWidget(b);
    bar->addSpacing(12);
    m_languageBox = new QComboBox(this);
    m_languageBox->setObjectName(QStringLiteral("scriptLanguage"));
    m_languageBox->addItem(qtr("Macro"));
    m_languageBox->addItem(QStringLiteral("Python"));
    m_languageBox->addItem(QStringLiteral("JavaScript"));
    m_languageBox->setToolTip(qtr("Macro: one command per line. Python: run by the computer's python3, working Sophicfire through the control channel. "
                                  "JavaScript: run in Sophicfire itself (dn, and p5-style drawing that makes real geometry), as one undo step."));
    bar->addWidget(new QLabel(qtr("Language:"), this));
    bar->addWidget(m_languageBox);
    // Card 39E: example sketches (JavaScript), each one opened as a new script.
    // A push button with a menu: macOS draws it as a pull-down with the arrow at the right, centred
    // (a tool button's arrow sat in the bottom corner, over the text).
    auto* examplesB = new QPushButton(qtr("Examples"), this);
    examplesB->setObjectName(QStringLiteral("scriptExamples"));
    examplesB->setAutoDefault(false);
    auto* examples = new QMenu(examplesB);
    for (const auto& ex : dn::code::creativeExamples()) {
        QAction* a = examples->addAction(QString::fromUtf8(ex.title));
        a->setData(QString::fromUtf8(ex.name));
        connect(a, &QAction::triggered, this, [this, name = QString::fromUtf8(ex.name)] { openExample(name); });
    }
    examplesB->setMenu(examples);
    bar->addWidget(examplesB);
    bar->addStretch(1);
    m_where = new QLabel(this);
    m_where->setObjectName(QStringLiteral("scriptWhere"));
    bar->addWidget(m_where);
    bar->addSpacing(12);
    m_runB = new QPushButton(qtr("Run"), this);
    m_runB->setObjectName(QStringLiteral("scriptRun"));
    m_runB->setToolTip(qtr("Run the code now (Cmd+Return)."));
    m_stopB = new QPushButton(qtr("Stop"), this);
    m_stopB->setObjectName(QStringLiteral("scriptStop"));
    // Card 77G: the output cleared by a button (the control channel's press reaches it: "Clear Output").
    auto* clearB = new QPushButton(qtr("Clear Output"), this);
    clearB->setObjectName(QStringLiteral("scriptClearOutput"));
    clearB->setToolTip(qtr("Empty the output below the code."));
    auto* closeB = new QPushButton(qtr("Close"), this);
    closeB->setObjectName(QStringLiteral("scriptClose"));
    closeB->setToolTip(qtr("Hide the window; the script stays for the next time."));
    // Card CODEGEN: the JavaScript kept in the model as a code generator (a parametric, re-runnable object).
    m_genB = new QPushButton(qtr("Save as Generator"), this);
    m_genB->setObjectName(QStringLiteral("scriptSaveGenerator"));
    m_genB->setToolTip(qtr("Keep this JavaScript in the model as a code generator: its parameters come from its \"// @param name type default min= max=\" "
                           "lines; it runs once now, and selecting what it made shows its values in Properties, where a changed value runs it again."));
    m_genB->setAutoDefault(false);
    bar->addWidget(m_genB);
    m_genB->setVisible(false);
    for (QPushButton* b : {m_runB, m_stopB, clearB, closeB}) {
        b->setAutoDefault(false);
        bar->addWidget(b);
    }
    m_stopB->setEnabled(false);
    v->addLayout(bar);

    m_split = new QSplitter(Qt::Vertical, this);
    m_split->setObjectName(QStringLiteral("scriptSplit"));
    m_text = new CodeEditor(m_split, CodeEditor::Language::Plain);  // line numbers, colours, indenting (2026-11-22)
    m_text->setObjectName(QStringLiteral("scriptText"));
    m_output = new QTextBrowser(m_split);
    m_output->setObjectName(QStringLiteral("scriptOutput"));
    m_output->setOpenLinks(false);
    m_output->setFont(mono());
    m_output->setPlaceholderText(qtr("Output (an error's line is a link: a click goes to it in the code)"));
    m_split->addWidget(m_text);
    m_split->addWidget(m_output);
    m_split->setStretchFactor(0, 5);
    m_split->setStretchFactor(1, 1);
    v->addWidget(m_split, 1);

    connect(newB, &QToolButton::clicked, this, [this] { newScript(m_language); });
    connect(openB, &QToolButton::clicked, this, [this] { openAsked(); });
    connect(saveB, &QToolButton::clicked, this, [this] { saveAsked(false); });
    connect(saveAsB, &QToolButton::clicked, this, [this] { saveAsked(true); });
    connect(m_runB, &QPushButton::clicked, this, [this] { run(); });
    connect(m_genB, &QPushButton::clicked, this, [this] { saveAsGenerator(); });
    connect(m_stopB, &QPushButton::clicked, this, [this] { stop(); });
    connect(closeB, &QPushButton::clicked, this, [this] { close(); });
    connect(clearB, &QPushButton::clicked, this, [this] { clearOutput(); });
    connect(m_output, &QTextBrowser::anchorClicked, this, [this](const QUrl& u) { outputLinkClicked(u.toString()); });
    connect(m_languageBox, &QComboBox::currentIndexChanged, this, [this](int i) {
        m_language = i == 2 ? Language::JavaScript : i == 1 ? Language::Python : Language::Macro;
        m_genB->setVisible(m_language == Language::JavaScript && bool(m_hooks.saveGenerator));  // card CODEGEN
        if (auto* code = qobject_cast<CodeEditor*>(m_text))
            code->setLanguage(m_language == Language::Python       ? CodeEditor::Language::Python
                              : m_language == Language::JavaScript ? CodeEditor::Language::JavaScript
                                                                   : CodeEditor::Language::Plain);
        updateTitle();
        m_text->setPlaceholderText(m_language == Language::Python
                                       ? qtr("import dnurbs\ndnurbs.command(\"Circle 0,0,0 5\")\nprint(dnurbs.state())")
                                   : m_language == Language::JavaScript
                                       ? qtr("for (let i = 0; i < 10; i++) circle(i * 12, 0, 10);\ndn.box([0, 20, 0], [40, 40, 10]);")
                                       : qtr("One command per line, as in a command file (; starts a comment)"));
    });
    connect(m_text->document(), &QTextDocument::modificationChanged, this, [this](bool) { updateTitle(); });
    connect(m_text, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        const QTextCursor c = m_text->textCursor();
        m_where->setText(qtr("Line %1, column %2", c.blockNumber() + 1, c.positionInBlock() + 1));
    });
    // Cmd+Return runs, Cmd+S saves, as in a script node's window; the window's own keys (the main window's menus are
    // the other window's).
    auto* runKey = new QAction(this);
    runKey->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Return), QKeySequence(Qt::CTRL | Qt::Key_Enter)});
    runKey->setShortcutContext(Qt::WindowShortcut);
    addAction(runKey);
    connect(runKey, &QAction::triggered, this, [this] { run(); });
    auto* saveKey = new QAction(this);
    saveKey->setShortcut(QKeySequence::Save);
    saveKey->setShortcutContext(Qt::WindowShortcut);
    addAction(saveKey);
    connect(saveKey, &QAction::triggered, this, [this] { saveAsked(false); });
    emit m_languageBox->currentIndexChanged(0);
    m_where->setText(qtr("Line %1, column %2", 1, 1));

    // Where it was last time; else as large as a script node's window.
    QSettings s;
    if (!restoreGeometry(s.value(QStringLiteral("scriptEditor/geometry")).toByteArray())) resize(900, 680);
    if (!m_split->restoreState(s.value(QStringLiteral("scriptEditor/split")).toByteArray())) m_split->setSizes({520, 140});
}

ScriptEditorWindow::Language ScriptEditorWindow::languageOfFile(const QString& path)
{
    const QString suffix = QFileInfo(path).suffix();
    if (suffix.compare(QStringLiteral("js"), Qt::CaseInsensitive) == 0) return Language::JavaScript;
    return suffix.compare(QStringLiteral("py"), Qt::CaseInsensitive) == 0 ? Language::Python : Language::Macro;
}

QString ScriptEditorWindow::runName() const { return m_path.isEmpty() ? QStringLiteral("untitled.py") : QFileInfo(m_path).fileName(); }

void ScriptEditorWindow::present()
{
    show();
    if (isMinimized()) showNormal();
    raise();
    activateWindow();
    m_text->setFocus();
}

void ScriptEditorWindow::remember() const
{
    QSettings s;
    s.setValue(QStringLiteral("scriptEditor/geometry"), saveGeometry());
    s.setValue(QStringLiteral("scriptEditor/split"), m_split->saveState());
}

void ScriptEditorWindow::closeEvent(QCloseEvent* e)
{
    remember();
    e->accept();  // hidden, not deleted: the script is there when it opens again
}

void ScriptEditorWindow::hideEvent(QHideEvent* e)
{
    if (!e->spontaneous()) remember();
    QWidget::hideEvent(e);
}

void ScriptEditorWindow::saveAsGenerator()
{
    if (!m_hooks.saveGenerator || m_language != Language::JavaScript) return;
    bool failed = false;
    const QString said = m_hooks.saveGenerator(m_text->toPlainText(), failed);
    if (!said.isEmpty()) appendOutput(said, failed);
}

void ScriptEditorWindow::setLanguage(Language language)
{
    m_languageBox->setCurrentIndex(language == Language::JavaScript ? 2 : language == Language::Python ? 1 : 0);
    m_language = language;
    m_genB->setVisible(m_language == Language::JavaScript && bool(m_hooks.saveGenerator));  // card CODEGEN
    updateTitle();
}

void ScriptEditorWindow::clearOutput()
{
    m_output->clear();
    if (auto* code = qobject_cast<CodeEditor*>(m_text)) code->setErrorLine(0);
}

void ScriptEditorWindow::newScript(Language language)
{
    m_path.clear();
    m_text->clear();
    m_output->clear();  // card 77G: a new script starts with an empty output
    m_text->document()->setModified(false);
    if (auto* code = qobject_cast<CodeEditor*>(m_text)) code->setErrorLine(0);
    setLanguage(language);
}

bool ScriptEditorWindow::openFile(const QString& path, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    m_text->setPlainText(QString::fromUtf8(f.readAll()));
    m_text->document()->setModified(false);
    if (auto* code = qobject_cast<CodeEditor*>(m_text)) code->setErrorLine(0);
    m_path = QFileInfo(path).absoluteFilePath();
    setLanguage(languageOfFile(path));
    return true;
}

bool ScriptEditorWindow::saveTo(const QString& path, QString* error)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(m_text->toPlainText().toUtf8()) < 0 || !f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    m_path = QFileInfo(path).absoluteFilePath();
    m_text->document()->setModified(false);
    updateTitle();
    return true;
}

bool ScriptEditorWindow::modified() const { return m_text->document()->isModified(); }

void ScriptEditorWindow::openAsked()
{
    const QString start = m_path.isEmpty() ? (m_hooks.folder ? m_hooks.folder() : QString()) : QFileInfo(m_path).path();
    const QString path = QFileDialog::getOpenFileName(this, qtr("Open Script"), start,
                                                      qtr("Scripts (*.py *.js *.txt *.macro);;Python (*.py);;JavaScript (*.js);;Macros (*.txt *.macro);;All files (*)"));
    if (path.isEmpty()) return;
    QString why;
    if (!openFile(path, &why)) appendOutput(qtr("Cannot open %1: %2", path, why), true);
}

void ScriptEditorWindow::saveAsked(bool as)
{
    QString path = m_path;
    if (as || path.isEmpty()) {
        const QString start = m_path.isEmpty() ? (m_hooks.folder ? m_hooks.folder() : QString()) : QFileInfo(m_path).path();
        const QString suggested = start + QStringLiteral("/") +
                                  (m_language == Language::Python       ? QStringLiteral("script.py")
                                   : m_language == Language::JavaScript ? QStringLiteral("sketch.js")
                                                                        : QStringLiteral("macro.txt"));
        path = QFileDialog::getSaveFileName(this, qtr("Save Script"), m_path.isEmpty() ? suggested : m_path,
                                            m_language == Language::Python       ? qtr("Python (*.py)")
                                            : m_language == Language::JavaScript ? qtr("JavaScript (*.js)")
                                                                                 : qtr("Macros (*.txt *.macro)"));
        if (path.isEmpty()) return;
    }
    QString why;
    if (!saveTo(path, &why)) appendOutput(qtr("Cannot save %1: %2", path, why), true);
}

void ScriptEditorWindow::appendOutput(const QString& text, bool error)
{
    QString t = text;
    while (t.endsWith(u'\n')) t.chop(1);
    if (t.isEmpty()) return;
    // An error's lines that name a line of this script: a Python traceback's `File "<this script>", line N` (not the
    // dnurbs module's own lines), else JavaScript's "line N: ...". The last one named is where it went wrong.
    static const QRegularExpression pyLine(QStringLiteral("File \"([^\"]+)\", line (\\d+)"));
    int errorLine = 0;
    QString html;
    const QStringList lines = t.split(u'\n');
    for (const QString& l : lines) {
        int at = 0;
        if (error) {
            if (const auto m = pyLine.match(l); m.hasMatch()) {
                if (QFileInfo(m.captured(1)).fileName() == runName()) at = m.captured(2).toInt();
            } else if (m_language == Language::JavaScript) {
                at = CodeEditor::lineOfError(l);
            }
        }
        QString escaped = l.toHtmlEscaped();
        if (at > 0) {
            errorLine = at;
            escaped = QStringLiteral("<a href=\"line:%1\" style=\"color:#c0392b\">%2</a>").arg(at).arg(escaped);
        }
        if (!html.isEmpty()) html += QStringLiteral("<br>");
        html += escaped;
    }
    m_output->append(QStringLiteral("<p style=\"white-space:pre-wrap; margin:0%1\">%2</p>")
                         .arg(error ? QStringLiteral("; color:#c0392b") : QString(), html));
    if (errorLine > 0)
        if (auto* code = qobject_cast<CodeEditor*>(m_text)) code->setErrorLine(errorLine, lines.last());
}

void ScriptEditorWindow::outputLinkClicked(const QString& href)
{
    if (!href.startsWith(QStringLiteral("line:"))) return;
    const int line = href.mid(5).toInt();
    if (line <= 0) return;
    if (auto* code = qobject_cast<CodeEditor*>(m_text)) code->goToLine(line);
}

void ScriptEditorWindow::run()
{
    const QString text = m_text->toPlainText();
    if (text.trimmed().isEmpty() || m_running) return;
    if (auto* code = qobject_cast<CodeEditor*>(m_text)) code->setErrorLine(0);
    if (m_language == Language::Macro) {
        if (m_hooks.runMacro) m_hooks.runMacro(text, m_path.isEmpty() ? qtr("script") : QFileInfo(m_path).fileName());
        return;
    }
    if (m_language == Language::JavaScript) {
        // Card 39E: run here and now (DNURBS's own engine); the output, and the error's line marked.
        if (!m_hooks.runJavaScript) return;
        bool failed = false;
        int line = 0;
        setRunning(true);
        const QString out = m_hooks.runJavaScript(text, failed, line);
        setRunning(false);
        appendOutput(out, failed);
        if (auto* code = qobject_cast<CodeEditor*>(m_text)) code->setErrorLine(failed ? line : 0, failed ? out : QString());
        return;
    }
    if (m_hooks.runPython) m_hooks.runPython(m_path, text);
}

bool ScriptEditorWindow::openExample(const QString& name)
{
    for (const auto& ex : dn::code::creativeExamples()) {
        if (name != QString::fromUtf8(ex.name)) continue;
        newScript(Language::JavaScript);
        m_text->setPlainText(QString::fromUtf8(ex.code));
        m_text->document()->setModified(false);
        updateTitle();
        appendOutput(qtr("Example: %1 (Run draws it; it is one undo step).", QString::fromUtf8(ex.title)));
        return true;
    }
    return false;
}

void ScriptEditorWindow::stop()
{
    if (m_hooks.stop) m_hooks.stop();
}

void ScriptEditorWindow::setRunning(bool running)
{
    m_running = running;
    m_runB->setEnabled(!running);
    m_stopB->setEnabled(running);
}

void ScriptEditorWindow::updateTitle()
{
    // "Script Editor — name * (Language)": the control channel's `windows` and `press` find it by "Script Editor".
    const QString name = m_path.isEmpty() ? qtr("untitled") : QFileInfo(m_path).fileName();
    setWindowTitle(QStringLiteral("%1 — %2%3 (%4)")
                       .arg(qtr("Script Editor"), name, modified() ? QStringLiteral(" *") : QString(),
                            m_language == Language::Python       ? QStringLiteral("Python")
                            : m_language == Language::JavaScript ? QStringLiteral("JavaScript")
                                                                 : qtr("Macro")));
}

// ---------------------------------------------------------------- Plug-ins

PlugInsDialog::PlugInsDialog(std::vector<ModuleRow> modules, std::vector<LibraryRow> libraries, const QString& scriptsFolder,
                             std::function<void()> openScriptsFolder, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(qtr("Plug-ins"));
    setObjectName(QStringLiteral("plugInsWindow"));
    auto* v = new QVBoxLayout(this);
    m_tabs = new QTabWidget(this);
    v->addWidget(m_tabs, 1);

    // Modules: the registry's groups of commands.
    auto* modulesPage = new QWidget(m_tabs);
    auto* mv = column(modulesPage);
    mv->addWidget(note(qtr("Sophicfire is one program: these parts are built into it and always loaded. Plugins you install (Python "
                           "commands and node kinds) are in Tools > Plugin Manager; macros and Python scripts are in Tools > Script "
                           "Editor."),
                       modulesPage));
    m_modules = new QTreeWidget(modulesPage);
    m_modules->setObjectName(QStringLiteral("modulesList"));
    m_modules->setRootIsDecorated(false);
    m_modules->setHeaderLabels({qtr("Module"), qtr("Commands done"), qtr("Status")});
    for (const ModuleRow& m : modules) {
        auto* it = new QTreeWidgetItem(m_modules);
        it->setText(0, m.name);
        it->setText(1, QStringLiteral("%1 / %2").arg(m.done).arg(m.total));
        it->setText(2, qtr("Built in, loaded"));
        it->setToolTip(0, m.key);
    }
    m_modules->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    mv->addWidget(m_modules, 1);
    m_tabs->addTab(modulesPage, qtr("Modules"));

    // Libraries and their versions.
    auto* libsPage = new QWidget(m_tabs);
    auto* lv = column(libsPage);
    m_libraries = new QTreeWidget(libsPage);
    m_libraries->setObjectName(QStringLiteral("librariesList"));
    m_libraries->setRootIsDecorated(false);
    m_libraries->setHeaderLabels({qtr("Library"), qtr("Version")});
    for (const LibraryRow& l : libraries) {
        auto* it = new QTreeWidgetItem(m_libraries);
        it->setText(0, l.name);
        it->setText(1, l.version);
    }
    m_libraries->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    lv->addWidget(m_libraries, 1);
    lv->addWidget(note(qtr("Licences: see THIRD_PARTY_NOTICES.md in the source."), libsPage));
    m_tabs->addTab(libsPage, qtr("Libraries"));

    // Packages: none to fetch; where one's own scripts live.
    auto* pkgPage = new QWidget(m_tabs);
    auto* pv = column(pkgPage);
    pv->addWidget(note(qtr("There is no package server: Sophicfire does not download code from the internet. Your own scripts and macros "
                           "are the way to add to it: keep scripts in the scripts folder, macros in the Macros panel."),
                       pkgPage));
    auto* folder = note(qtr("Scripts folder: %1", scriptsFolder), pkgPage);
    folder->setObjectName(QStringLiteral("scriptsFolder"));
    pv->addWidget(folder);
    auto* openB = new QPushButton(qtr("Open Scripts Folder"), pkgPage);
    openB->setAutoDefault(false);
    connect(openB, &QToolButton::clicked, this, [openScriptsFolder] {
        if (openScriptsFolder) openScriptsFolder();
    });
    auto* row = new QHBoxLayout;
    row->addWidget(openB);
    row->addStretch(1);
    pv->addLayout(row);
    pv->addStretch(1);
    m_tabs->addTab(pkgPage, qtr("Packages"));

    auto* box = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(box);
    resize(560, 440);
}

void PlugInsDialog::showPage(Page page) { m_tabs->setCurrentIndex(int(page)); }
int PlugInsDialog::page() const { return m_tabs->currentIndex(); }
int PlugInsDialog::moduleCount() const { return m_modules->topLevelItemCount(); }
QString PlugInsDialog::moduleText(int row, int column) const
{
    const QTreeWidgetItem* it = m_modules->topLevelItem(row);
    return it ? it->text(column) : QString();
}
int PlugInsDialog::libraryCount() const { return m_libraries->topLevelItemCount(); }
QString PlugInsDialog::libraryText(int row, int column) const
{
    const QTreeWidgetItem* it = m_libraries->topLevelItem(row);
    return it ? it->text(column) : QString();
}

// ---------------------------------------------------------------- Support

SupportDialog::SupportDialog(std::function<void()> commandHelp, std::function<void()> systemInfo, std::function<QString()> report,
                             QWidget* parent)
    : QDialog(parent), m_report(std::move(report))
{
    setWindowTitle(qtr("Support"));
    setObjectName(QStringLiteral("supportWindow"));
    auto* v = new QVBoxLayout(this);
    v->addWidget(note(qtr("<b>Help with a command:</b> every finished command has a card (Help > Command Help; it follows the running command) "
                          "saying what it does, its options and what was decided about it."),
                      this));
    v->addWidget(note(qtr("<b>Asking a question or reporting a problem:</b> say what you did, what you expected and what happened, "
                          "and add the report below (System Info and the last lines of the command history). Attach the model when "
                          "you can."),
                      this));
    v->addWidget(note(qtr("<b>Learning Sophicfire:</b> Window > Tutorials lists lessons, each one a command card."), this));
    auto* row = new QHBoxLayout;
    auto* helpB = new QPushButton(qtr("Command Help"), this);
    auto* infoB = new QPushButton(qtr("System Info"), this);
    auto* copyB = new QPushButton(qtr("Copy Report"), this);
    for (QPushButton* b : {helpB, infoB, copyB}) {
        b->setAutoDefault(false);
        row->addWidget(b);
    }
    row->addStretch(1);
    v->addLayout(row);
    connect(helpB, &QPushButton::clicked, this, [this, commandHelp] {
        if (commandHelp) commandHelp();
        accept();
    });
    connect(infoB, &QPushButton::clicked, this, [systemInfo] {
        if (systemInfo) systemInfo();
    });
    connect(copyB, &QPushButton::clicked, this, [this] { copyReport(); });
    auto* box = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(box);
    resize(520, 300);
}

void SupportDialog::copyReport()
{
    if (m_report) QApplication::clipboard()->setText(m_report());
}

// ---------------------------------------------------------------- Tutorials

std::vector<Lesson> tutorialLessons()
{
    return {
        {qtr("Draw your first line"), qtr("Points by clicking or typing coordinates; lengths and angles locked."), QStringLiteral("line.md")},
        {qtr("Polylines and circles"), qtr("Several segments in one go; circles by centre and radius."), QStringLiteral("polyline_lines.md")},
        {qtr("Select and delete"), qtr("Click, window and crossing selection; SelAll, Invert, Delete."), QStringLiteral("select_delete.md")},
        {qtr("Snap to objects"), qtr("End, Mid, Int, Near, Perp while picking points."), QStringLiteral("osnap.md")},
        {qtr("Move and copy"), qtr("By picking or typing distances; the preview follows the cursor."), QStringLiteral("move_copy.md")},
        {qtr("Rotate, scale and mirror"), qtr("The other everyday transforms."), QStringLiteral("rotate_scale_mirror.md")},
        {qtr("The gumball"), qtr("Drag arrows, arcs and boxes to move, turn and scale."), QStringLiteral("gumball.md")},
        {qtr("Layers"), qtr("Put objects on layers; hide, lock and colour them together."), QStringLiteral("layers_panel.md")},
        {qtr("A box and its extrusions"), qtr("Solids from a base and a height; curves pulled into surfaces."), QStringLiteral("extrude_crv.md")},
        {qtr("Lofted surfaces"), qtr("A surface through a row of curves."), QStringLiteral("loft.md")},
        {qtr("Booleans"), qtr("Union, difference and intersection of solids."), QStringLiteral("boolean.md")},
        {qtr("SubD basics"), qtr("Smooth shapes from a few faces you push and pull."), QStringLiteral("subd_basics.md")},
        {qtr("Named views"), qtr("Save a view and come back to it."), QStringLiteral("named_views.md")},
        {qtr("Macros and command files"), qtr("A list of commands run as one."), QStringLiteral("tools_files.md")},
        {qtr("Scripts and links"), qtr("The Script Editor (macros and Python), plug-ins, links on objects."), QStringLiteral("scripting_extensions.md")},
        {qtr("Letting an AI work Sophicfire"), qtr("The control channel: what an AI client can and cannot do."), QStringLiteral("control_channel.md")},
    };
}

TutorialsDialog::TutorialsDialog(std::vector<Lesson> lessons, std::function<void(const QString&)> open, QWidget* parent)
    : QDialog(parent), m_lessons(std::move(lessons)), m_open(std::move(open))
{
    setWindowTitle(qtr("Tutorials"));
    setObjectName(QStringLiteral("tutorialsWindow"));
    auto* v = new QVBoxLayout(this);
    v->addWidget(note(qtr("Lessons in order, each one of Sophicfire's own command cards. Double-click one to read it in Command Help."), this));
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("lessonsList"));
    m_list->setWordWrap(true);
    int n = 1;
    for (const Lesson& l : m_lessons) {
        auto* it = new QListWidgetItem(QStringLiteral("%1. %2").arg(n++).arg(l.title), m_list);
        it->setToolTip(l.summary);
    }
    v->addWidget(m_list, 1);
    auto* summary = note(QString(), this);
    summary->setObjectName(QStringLiteral("lessonSummary"));
    v->addWidget(summary);
    connect(m_list, &QListWidget::currentRowChanged, this, [this, summary](int row) {
        summary->setText(row >= 0 && row < int(m_lessons.size()) ? m_lessons[size_t(row)].summary : QString());
    });
    m_list->setCurrentRow(0);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) { openRow(m_list->row(it)); });
    auto* box = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* openB = box->addButton(qtr("Open"), QDialogButtonBox::ActionRole);
    connect(openB, &QToolButton::clicked, this, [this] { openRow(m_list->currentRow()); });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(box);
    resize(520, 480);
}

int TutorialsDialog::count() const { return int(m_lessons.size()); }

void TutorialsDialog::openRow(int row)
{
    if (row < 0 || row >= int(m_lessons.size())) return;
    if (m_open) m_open(m_lessons[size_t(row)].card);
}
