// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CommandHistoryWindow.h"
#include "Language.h"

#include <QApplication>
#include <QClipboard>
#include <QColor>
#include <QFont>
#include <QFile>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QTextCursor>
#include <QTextDocument>
#include <QVBoxLayout>

CommandHistoryWindow::CommandHistoryWindow(QWidget* parent) : QDialog(parent, Qt::Tool)
{
    setWindowTitle(qtr("Command History"));
    setObjectName(QStringLiteral("CommandHistory"));
    setModal(false);
    resize(560, 420);
    // Card 71D: two pages, the history as said and every action as a command line.
    auto* outer = new QVBoxLayout(this);
    m_tabs = new QTabWidget;
    m_tabs->setObjectName(QStringLiteral("historyTabs"));
    outer->addWidget(m_tabs);
    auto* page = new QWidget;
    m_tabs->addTab(page, qtr("Command history"));
    auto* v = new QVBoxLayout(page);
    auto* top = new QHBoxLayout;
    m_search = new QLineEdit;
    m_search->setPlaceholderText(qtr("Search"));
    m_search->setClearButtonEnabled(true);
    m_found = new QLabel;
    top->addWidget(m_search, 1);
    top->addWidget(m_found);
    v->addLayout(top);
    m_text = new QPlainTextEdit;
    m_text->setReadOnly(true);
    m_text->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    m_text->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    v->addWidget(m_text, 1);
    auto* buttons = new QHBoxLayout;
    auto* copy = new QPushButton(qtr("Copy"));
    auto* save = new QPushButton(qtr("Save..."));
    auto* close = new QPushButton(qtr("Close"));
    copy->setObjectName(QStringLiteral("copy"));
    save->setObjectName(QStringLiteral("save"));
    buttons->addWidget(copy);
    buttons->addWidget(save);
    buttons->addStretch(1);
    v->addLayout(buttons);
    // ---- Card 71D: "All actions".
    auto* actionsPage = new QWidget;
    actionsPage->setObjectName(QStringLiteral("allActionsPage"));
    m_tabs->addTab(actionsPage, qtr("All actions"));
    auto* av = new QVBoxLayout(actionsPage);
    auto* hint = new QLabel(qtr("Each action as a command line: pick lines (Shift or Cmd for several) and save them as a macro or a Python "
                                "script. Grey lines are notes: done by hand with no command form yet, never run."));
    hint->setWordWrap(true);
    av->addWidget(hint);
    m_actions = new QListWidget;
    m_actions->setObjectName(QStringLiteral("allActions"));
    m_actions->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_actions->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_actions->setUniformItemSizes(true);
    av->addWidget(m_actions, 1);
    auto* ab = new QHBoxLayout;
    auto* copyActions = new QPushButton(qtr("Copy"));
    auto* asMacro = new QPushButton(qtr("Save as Macro..."));
    auto* asPython = new QPushButton(qtr("Save as Python..."));
    copyActions->setObjectName(QStringLiteral("copyActions"));
    asMacro->setObjectName(QStringLiteral("saveActionsMacro"));
    asPython->setObjectName(QStringLiteral("saveActionsPython"));
    ab->addWidget(copyActions);
    ab->addWidget(asMacro);
    ab->addWidget(asPython);
    ab->addStretch(1);
    av->addLayout(ab);
    connect(copyActions, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(selectedActionLines().join(u'\n')); });
    connect(asMacro, &QPushButton::clicked, this, [this] {
        if (m_saveActions) m_saveActions(selectedActionLines(), false);
    });
    connect(asPython, &QPushButton::clicked, this, [this] {
        if (m_saveActions) m_saveActions(selectedActionLines(), true);
    });
    auto* bottom = new QHBoxLayout;
    bottom->addStretch(1);
    bottom->addWidget(close);
    outer->addLayout(bottom);
    connect(copy, &QPushButton::clicked, this, [this] { copyText(); });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(m_search, &QLineEdit::returnPressed, this, [this] { find(m_search->text()); });
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& t) {
        m_text->moveCursor(QTextCursor::Start);
        if (t.isEmpty()) m_found->clear();
        else find(t);
    });
    connect(save, &QPushButton::clicked, this, [this] {
        if (m_save) m_save();
    });
}

void CommandHistoryWindow::setLines(const QStringList& lines)
{
    m_text->setPlainText(lines.join(QLatin1Char('\n')));
    m_text->moveCursor(QTextCursor::End);
}

void CommandHistoryWindow::appendLine(const QString& line)
{
    m_text->appendPlainText(line);  // scrolls to the end unless the user has scrolled up
}

QString CommandHistoryWindow::text() const { return m_text->toPlainText(); }

// ---- Card 71D: "All actions"

void CommandHistoryWindow::setActions(const std::vector<ActionRow>& rows)
{
    m_actions->clear();
    for (const ActionRow& r : rows) appendAction(r);
}

void CommandHistoryWindow::appendAction(const ActionRow& row)
{
    const bool note = row.line.startsWith(QStringLiteral("# note: "));
    auto* item = new QListWidgetItem((row.ai ? QStringLiteral("[AI] ") : QString()) + row.line);
    item->setData(Qt::UserRole, row.line);
    if (note) {
        item->setForeground(QColor(130, 130, 130));
        QFont f = item->font();
        f.setItalic(true);
        item->setFont(f);
    }
    // Follows the latest line unless the user has scrolled up to read.
    QScrollBar* bar = m_actions->verticalScrollBar();
    const bool atEnd = !bar || bar->value() >= bar->maximum() - 2;
    m_actions->addItem(item);
    while (m_actions->count() > 5000) delete m_actions->takeItem(0);
    if (atEnd) m_actions->scrollToBottom();
}

QStringList CommandHistoryWindow::selectedActionLines() const
{
    QStringList out;
    bool any = false;
    for (int i = 0; i < m_actions->count(); ++i)
        if (m_actions->item(i)->isSelected()) any = true;
    for (int i = 0; i < m_actions->count(); ++i)
        if (!any || m_actions->item(i)->isSelected()) out << m_actions->item(i)->data(Qt::UserRole).toString();
    return out;
}

void CommandHistoryWindow::showActions() { m_tabs->setCurrentIndex(1); }

void CommandHistoryWindow::copyText()
{
    const QString part = m_text->textCursor().selectedText();
    // A selection's line breaks come as paragraph separators.
    QApplication::clipboard()->setText(part.isEmpty() ? text() : QString(part).replace(QChar(0x2029), QLatin1Char('\n')));
}

bool CommandHistoryWindow::saveTo(const QString& path) const
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) return false;
    const QByteArray bytes = (text() + QLatin1Char('\n')).toUtf8();
    return f.write(bytes) == bytes.size();
}

bool CommandHistoryWindow::find(const QString& what)
{
    if (what.isEmpty()) return false;
    if (!m_text->find(what)) {
        m_text->moveCursor(QTextCursor::Start);
        if (!m_text->find(what)) {
            m_found->setText(qtr("not found"));
            return false;
        }
    }
    m_found->setText(qtr("%1 found", m_text->toPlainText().count(what, Qt::CaseInsensitive)));
    return true;
}

QString resetExplanation()
{
    return qtr(
        "Reset puts Sophicfire's settings back as they were when it was first opened:\n\n"
        "  • the window's place and size, the panels and the toolbars\n"
        "  • object snaps, Ortho, the gumball and its alignment, nudge steps\n"
        "  • shadows, soft editing, SubD display, ViewCapture options, the selection filter\n\n"
        "Your models, their objects and files are not changed. This window then opens again with the settings "
        "as new; its undo history starts afresh.");
}

int resetSettings(QSettings& settings)
{
    const int n = int(settings.allKeys().size());
    settings.clear();
    settings.sync();
    return n;
}
