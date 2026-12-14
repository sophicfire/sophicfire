// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Named Selections, Named Positions, Snapshots, Notes, Linetypes, Document Text and Notifications panels,
// SaveWindowLayout / WindowLayout and ShowObjectSnapsUnderCursor (docs/commands/panels_named.md). The model's side is in
// core/NamedItems, the panels in NamedPanels, the window layouts' storage in WindowLayouts (each tested on its own).

#include "MainWindow.h"
#include "Language.h"

#include <QActionGroup>
#include <QDateTime>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QInputDialog>
#include <QLineEdit>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QToolBar>

#include "NamedPanels.h"
#include "PlaceholderIcon.h"
#include "ViewportWidget.h"
#include "WindowLayouts.h"
#include "core/NamedItems.h"

namespace {
QString unquoted(QString s)
{
    s = s.trimmed();
    if (s.size() > 1 && s.startsWith(u'"') && s.endsWith(u'"')) s = s.mid(1, s.size() - 2);
    return s;
}
}  // namespace

void MainWindow::installNamedPanelHooks()
{
    ViewportWidget::setSnapNamesShown(QSettings().value(QStringLiteral("osnap/showUnderCursor"), true).toBool());
    if (!m_panels || !m_panelActions) return;
    auto* strip = m_panels->parentWidget() ? m_panels->parentWidget()->findChild<QToolBar*>() : nullptr;
    if (!strip) return;
    auto changed = [this] {
        if (!m_loading) setWindowModified(true);
    };
    auto askName = [this](const QString& title, const QString& suggested) {
        bool ok = false;
        const QString n = QInputDialog::getText(this, title, qtr("Name:"), QLineEdit::Normal, suggested, &ok);
        return ok ? n : QString();
    };
    auto add = [&](QWidget* panel, const char* objectName, const QString& art, const QString& label, const QString& tip) {
        panel->setObjectName(QString::fromLatin1(objectName));
        const int index = m_panels->addWidget(panel);
        QAction* a = strip->addAction(PlaceholderIcon::hasArtwork(art) ? PlaceholderIcon::forCommand(art, label, true) : PlaceholderIcon::make(label, false),
                                      label);
        a->setToolTip(tip);
        a->setCheckable(true);
        m_panelActions->addAction(a);
        connect(a, &QAction::triggered, this, [this, index] { showPanel(index); });
    };
    NamedItemsPanel::Hooks h;
    h.askName = askName;
    h.say = [this](const QString& line) { say(line); };
    h.changed = changed;
    h.captureWindow = [this](dn::Snapshot& s) { captureSnapshotWindow(s); };
    h.applyWindow = [this](const dn::Snapshot& s) { applySnapshotWindow(s); };
    static const char* const objectNames[] = {"namedSelectionsPanel", "namedPositionsPanel", "snapshotsPanel"};
    static const char* const arts[] = {"window.named_selections", "window.named_position", "window.snapshots"};
    static const char* const labels[] = {"Named Selections", "Named Positions", "Snapshots"};
    for (int k = 0; k < 3; ++k) {
        m_namedPanels[k] = new NamedItemsPanel(m_doc, NamedItemsPanel::Kind(k), h, m_panels);
        add(m_namedPanels[k], objectNames[k], QString::fromLatin1(arts[k]), QString::fromLatin1(labels[k]), qtr(QString::fromLatin1(labels[k])));
    }
    m_notesPanel = new NotesPanel(m_doc, changed, m_panels);
    add(m_notesPanel, "notesPanel", QStringLiteral("window.notes"), QStringLiteral("Notes"), qtr("Notes: the file's notes"));
    LinetypesPanel::Hooks lh;
    lh.askText = [this](const QString& title, const QString& label, const QString& text) {
        bool ok = false;
        const QString t = QInputDialog::getText(this, title, label, QLineEdit::Normal, text, &ok);
        return ok ? t : QString();
    };
    lh.say = [this](const QString& line) { say(line); };
    lh.changed = [this, changed] {
        changed();
        for (auto* v : m_viewports) v->update();
    };
    m_linetypesPanel = new LinetypesPanel(m_doc, lh, m_panels);
    add(m_linetypesPanel, "linetypesPanel", QStringLiteral("window.linetypes"), QStringLiteral("Linetypes"), qtr("Linetypes: the linetype table"));
    m_docTextPanel = new DocumentTextPanel(m_doc, changed, m_panels);
    add(m_docTextPanel, "documentTextPanel", QStringLiteral("window.document_text"), QStringLiteral("Document Text"),
        qtr("DocumentText: the file's text fields %<DocumentText(\"key\")>%"));
    m_notificationsPanel = new NotificationsPanel(m_panels);
    add(m_notificationsPanel, "notificationsPanel", QStringLiteral("window.notifications"), QStringLiteral("Notifications"),
        qtr("Notifications: messages outside the command line"));

    // A file changed or removed outside DNURBS: told in Notifications.
    m_fileWatcher = new QFileSystemWatcher(this);
    connect(m_fileWatcher, &QFileSystemWatcher::fileChanged, this, [this](const QString& path) {
        if (path != m_path) return;
        const QFileInfo info(path);
        if (!info.exists()) notifyUser(qtr("%1 was moved or deleted outside Sophicfire.", info.fileName()));
        else if (info.lastModified() > m_watchedSince.addSecs(1))
            notifyUser(qtr("%1 was changed outside Sophicfire. RevertToSaved reads it again.", info.fileName()));
        if (info.exists() && !m_fileWatcher->files().contains(path)) m_fileWatcher->addPath(path);  // some editors replace the file
    });
}

void MainWindow::refreshNamedPanels()
{
    for (auto* p : m_namedPanels)
        if (p) p->refresh();
    if (m_notesPanel) m_notesPanel->refresh();
    if (m_linetypesPanel) m_linetypesPanel->refresh();
    if (m_docTextPanel) m_docTextPanel->refresh();
}

void MainWindow::watchModelFile(const QString& path)
{
    if (!m_fileWatcher) return;
    if (!m_fileWatcher->files().isEmpty()) m_fileWatcher->removePaths(m_fileWatcher->files());
    m_watchedSince = QFileInfo(path).lastModified();
    if (!path.isEmpty() && QFileInfo::exists(path)) m_fileWatcher->addPath(path);
}

void MainWindow::namedPanelsFileOpened(const QString& path)
{
    watchModelFile(path);
    refreshNamedPanels();
    if (!m_doc.named().notes.text.empty()) {
        notifyUser(qtr("%1 has notes (Notes panel).", QFileInfo(path).fileName()));
        if (m_doc.named().notes.showOnOpen && m_notesPanel) showPanel(m_panels->indexOf(m_notesPanel));
    }
}

void MainWindow::notifyUser(const QString& text)
{
    if (m_notificationsPanel) m_notificationsPanel->add(text);
    statusBar()->showMessage(text, 6000);
}

void MainWindow::captureSnapshotWindow(dn::Snapshot& s)
{
    s.views.clear();
    s.displayModes.clear();
    for (ViewportWidget* vp : m_viewports) {
        if (s.parts.views) s.views.push_back(vp->namedView(vp->title()));
        if (s.parts.display) s.displayModes.push_back(ViewportWidget::displayModeName(vp->displayMode()).toStdString());
    }
}

void MainWindow::applySnapshotWindow(const dn::Snapshot& s)
{
    for (int i = 0; i < int(m_viewports.size()); ++i) {
        ViewportWidget* vp = m_viewports[i];
        if (s.parts.views && i < int(s.views.size())) vp->applyNamedView(s.views[size_t(i)], false);
        if (s.parts.display && i < int(s.displayModes.size()))
            if (const auto m = ViewportWidget::displayModeNamed(QString::fromStdString(s.displayModes[size_t(i)]))) vp->setDisplayMode(*m);
    }
    if (ViewportWidget* vp = activeViewport()) m_runner.setCPlane(vp->cplane());
}

QList<QSplitter*> MainWindow::layoutSplitters() const
{
    QList<QSplitter*> out;
    if (m_panels && m_panels->parentWidget())
        if (auto* middle = qobject_cast<QSplitter*>(m_panels->parentWidget()->parentWidget())) out << middle;
    if (m_rows) {
        out << m_rows;
        for (int i = 0; i < m_rows->count(); ++i)
            if (auto* row = qobject_cast<QSplitter*>(m_rows->widget(i))) out << row;
    }
    return out;
}

void MainWindow::saveWindowLayout(QString name)
{
    name = unquoted(name);
    QSettings settings;
    if (name.isEmpty()) {
        QStringList used = WindowLayouts::names(settings);
        QString suggested;
        for (int i = 1;; ++i)
            if (!used.contains(suggested = QStringLiteral("Layout %1").arg(i, 2, 10, QLatin1Char('0')), Qt::CaseInsensitive)) break;
        bool ok = false;
        name = QInputDialog::getText(this, qtr("Save Window Layout"), qtr("Name:"), QLineEdit::Normal, suggested, &ok).trimmed();
        if (!ok || name.isEmpty()) return;
    }
    WindowLayouts::save(settings, name,
                        WindowLayouts::capture(this, layoutSplitters(), m_panels ? m_panels->currentIndex() : -1, m_toolTabs ? m_toolTabs->currentIndex() : -1));
    say(qtr("Window layout \"%1\" saved.", name));
}

bool MainWindow::applyWindowLayout(QString name)
{
    name = unquoted(name);
    QSettings settings;
    const QStringList names = WindowLayouts::names(settings);
    if (names.isEmpty()) {
        say(qtr("No window layouts saved yet: SaveWindowLayout saves one."));
        return false;
    }
    if (name.isEmpty()) {
        bool ok = false;
        name = QInputDialog::getItem(this, qtr("Window Layout"), qtr("Layout:"), names, 0, false, &ok);
        if (!ok || name.isEmpty()) return false;
    }
    WindowLayoutState st;
    if (!WindowLayouts::load(settings, name, st)) {
        say(qtr("No window layout \"%1\". Saved: %2", name, names.join(QStringLiteral(", "))));
        return false;
    }
    WindowLayouts::apply(st, this, layoutSplitters());
    if (st.panel >= 0 && m_panels && st.panel < m_panels->count()) showPanel(st.panel);
    if (st.toolTab >= 0 && m_toolTabs && st.toolTab < m_toolTabs->count()) m_toolTabs->setCurrentIndex(st.toolTab);
    say(qtr("Window layout \"%1\".", name));
    return true;
}

bool MainWindow::runNamedPanelCommand(const QString& text)
{
    const QString name = text.section(u' ', 0, 0).trimmed().toLower();
    const QString rest = text.section(u' ', 1).trimmed();
    auto toggle = [this](QWidget* panel) {
        if (!panel || !m_panels) return;
        showPanel(m_panels->currentWidget() == panel ? 0 : m_panels->indexOf(panel));
    };
    // The three named lists: shown; or "<Command> Save|Select|Add|Restore|Update|Delete <name>" for scripts and the
    // command line.
    const int kind = name == u"namedselections" ? 0 : name == u"namedposition" || name == u"namedpositions" ? 1 : name == u"snapshots" ? 2 : -1;
    if (kind >= 0) {
        NamedItemsPanel* p = m_namedPanels[kind];
        if (!p) return true;
        if (rest.isEmpty()) {
            toggle(p);
            return true;
        }
        showPanel(m_panels->indexOf(p));
        const QString op = rest.section(u' ', 0, 0).toLower();
        const QString arg = unquoted(rest.section(u' ', 1));
        const int i = p->indexOf(arg);
        auto need = [&] {
            if (i < 0) say(qtr("No \"%1\".", arg));
            return i >= 0;
        };
        if (op == u"save") p->save(arg);
        else if (op == u"select" || op == u"restore") need() && p->restore(i);
        else if (op == u"add") need() && p->restore(i, true);
        else if (op == u"update") need() && p->update(i);
        else if (op == u"delete") need() && p->remove(i);
        else say(kind == 0 ? qtr("Options: Save, Select, Add, Update, Delete, each with a name.") : qtr("Options: Save, Restore, Update, Delete, each with a name."));
        return true;
    }
    if (name == u"notes") {
        toggle(m_notesPanel);
        return true;
    }
    if (name == u"linetypes") {
        toggle(m_linetypesPanel);
        return true;
    }
    if (name == u"documenttext") {
        toggle(m_docTextPanel);
        return true;
    }
    if (name == u"notifications") {
        toggle(m_notificationsPanel);
        return true;
    }
    if (name == u"savewindowlayout") {
        saveWindowLayout(rest);
        return true;
    }
    if (name == u"windowlayout") {
        applyWindowLayout(rest);
        return true;
    }
    if (name == u"showobjectsnapsundercursor") {
        const QString r = rest.toLower();
        const bool on = r == u"on" || r == u"yes" ? true : r == u"off" || r == u"no" ? false : !ViewportWidget::snapNamesShown();
        ViewportWidget::setSnapNamesShown(on);
        QSettings().setValue(QStringLiteral("osnap/showUnderCursor"), on);
        for (auto* v : m_viewports) v->update();
        say(on ? qtr("ShowObjectSnapsUnderCursor: on") : qtr("ShowObjectSnapsUnderCursor: off"));
        return true;
    }
    return false;
}
