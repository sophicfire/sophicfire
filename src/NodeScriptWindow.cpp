// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// A script node's code in a window of its own (2026-11-22, the user: the side panel's code box was far too small and
// bare to write real code in). A large CodeEditor (line numbers, colours, indenting, Cmd+/), Run (Cmd+Return) and Run on
// change as in the panel, the line an error names marked and a click on the message going there, and what the node
// says (errors, warnings, notes) underneath. One window per node; it follows the node: code changed elsewhere comes in
// while nothing is typed here, and the window closes when the node goes.
#include "FloatAboveMain.h"
#include "NodeExtras.h"

#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMap>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>

#include "CodeEditor.h"
#include "Language.h"
#include "NodeEditor.h"
#include "core/nodes/ScriptNode.h"

using namespace dn::nodes;

namespace {

class ScriptWindow : public QWidget {
public:
    ScriptWindow(NodeEditorWindow* editor, NodeId id) : QWidget(editor, kFloatAboveMain), m_editor(editor), m_id(id)
    {
        floatAboveMain(this);  // stays above the main window (FloatAboveMain.h)
        setAttribute(Qt::WA_DeleteOnClose);
        setObjectName(QStringLiteral("scriptWindow"));
        const Node* n = editor->graph().node(id);
        const ScriptSpec spec = scriptSpecOf(*n);
        m_code = new CodeEditor(this, spec.js ? CodeEditor::Language::JavaScript : CodeEditor::Language::Python);
        m_code->setObjectName(QStringLiteral("scriptWindowCode"));
        m_code->setPlainText(QString::fromStdString(spec.code));
        m_applied = spec.code;

        auto* run = new QPushButton(qtr("Run"), this);
        run->setObjectName(QStringLiteral("scriptWindowRun"));
        run->setToolTip(qtr("Run the code now (Cmd+Return)."));
        m_onChange = new QCheckBox(qtr("Run on change"), this);
        m_onChange->setToolTip(qtr("Run the code a moment after you stop typing."));
        m_onChange->setChecked(QSettings().value(QStringLiteral("nodeEditor/scriptRunOnChange"), true).toBool());
        m_where = new QLabel(this);
        auto* bar = new QHBoxLayout;
        bar->addWidget(run);
        bar->addWidget(m_onChange);
        bar->addStretch();
        bar->addWidget(m_where);

        m_messages = new QTextBrowser(this);
        m_messages->setObjectName(QStringLiteral("scriptWindowMessages"));
        m_messages->setOpenLinks(false);
        m_messages->setPlaceholderText(qtr("What the node says when it runs (errors, warnings) shows here."));
        connect(m_messages, &QTextBrowser::anchorClicked, this, [this](const QUrl& u) { m_code->goToLine(u.path().toInt()); });

        auto* split = new QSplitter(Qt::Vertical, this);
        split->addWidget(m_code);
        split->addWidget(m_messages);
        split->setStretchFactor(0, 5);
        split->setStretchFactor(1, 1);
        auto* v = new QVBoxLayout(this);
        v->addLayout(bar);
        v->addWidget(split, 1);
        resize(900, 680);

        m_typing = new QTimer(this);
        m_typing->setSingleShot(true);
        m_typing->setInterval(700);
        connect(m_typing, &QTimer::timeout, this, [this] { apply(); });
        connect(run, &QPushButton::clicked, this, [this] { apply(); });
        connect(m_onChange, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("nodeEditor/scriptRunOnChange"), on); });
        connect(m_code, &QPlainTextEdit::textChanged, this, [this] {
            if (m_loading) return;
            if (m_onChange->isChecked()) m_typing->start();
            refreshTitle();
        });
        connect(m_code, &QPlainTextEdit::cursorPositionChanged, this, [this] {
            const QTextCursor c = m_code->textCursor();
            m_where->setText(qtr("Line %1, column %2", c.blockNumber() + 1, c.positionInBlock() + 1));
        });
        auto* runKey = new QAction(this);
        runKey->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Return), QKeySequence(Qt::CTRL | Qt::Key_Enter), QKeySequence::Save});
        addAction(runKey);
        connect(runKey, &QAction::triggered, this, [this] { apply(); });

        auto* poll = new QTimer(this);  // the node's messages, and its code changed elsewhere
        connect(poll, &QTimer::timeout, this, [this] { follow(); });
        poll->start(300);
        follow();
        refreshTitle();
        m_where->setText(qtr("Line %1, column %2", 1, 1));
        m_code->setFocus();
    }

    NodeId id() const { return m_id; }

protected:
    void closeEvent(QCloseEvent* e) override
    {
        if (m_editor && m_editor->graph().node(m_id) && m_code->toPlainText().toStdString() != m_applied) apply();  // nothing typed is lost
        e->accept();
    }

private:
    void apply()
    {
        m_typing->stop();
        const Node* n = m_editor ? m_editor->graph().node(m_id) : nullptr;
        if (!n) return;
        const std::string text = m_code->toPlainText().toStdString();
        ScriptSpec s = scriptSpecOf(*n);
        if (text == s.code) {
            m_applied = text;
            refreshTitle();
            return;
        }
        s.code = text;
        std::string why;
        Graph trial = m_editor->graph();
        if (!setScriptSpec(trial, m_id, s, &why)) {
            m_editor->say(QString::fromStdString(why));
            return;
        }
        m_editor->edit(qtr("Edit Script"), [&] { setScriptSpec(m_editor->graph(), m_id, s); });
        m_applied = text;
        refreshTitle();
    }

    void follow()
    {
        const Node* n = m_editor ? m_editor->graph().node(m_id) : nullptr;
        if (!n) {
            close();
            return;
        }
        // Changed elsewhere (the side panel, undo, MCP) while nothing waits here: take it.
        const std::string now = scriptSpecOf(*n).code;
        if (now != m_applied && m_code->toPlainText().toStdString() == m_applied) {
            m_loading = true;
            const int pos = m_code->textCursor().position();
            m_code->setPlainText(QString::fromStdString(now));
            QTextCursor c = m_code->textCursor();
            c.setPosition(std::min(pos, int(m_code->toPlainText().size())));
            m_code->setTextCursor(c);
            m_loading = false;
            m_applied = now;
        }
        const NodeState* s = m_editor->graph().state(m_id);
        QString html, plain;
        int errorLine = 0;
        auto line = [&](const std::string& text, const char* colour) {
            QString t = QString::fromStdString(text).toHtmlEscaped();
            const int at = CodeEditor::lineOfError(QString::fromStdString(text));
            if (at > 0) t = QStringLiteral("<a href='line:%1' style='color:%2'>%3</a>").arg(at).arg(QLatin1String(colour), t);
            html += QStringLiteral("<div style='color:%1; white-space:pre-wrap'>%2</div>").arg(QLatin1String(colour), t);
            plain += QString::fromStdString(text) + u'\n';
        };
        if (s) {
            if (!s->error.empty()) {
                line(s->error, "#c02020");
                errorLine = CodeEditor::lineOfError(QString::fromStdString(s->error));
            }
            for (const std::string& w : s->warnings) line(w, "#a06000");
            for (const std::string& w : s->notes) line(w, "#667");
            if (s->dirty) html += QStringLiteral("<div style='color:#667'>%1</div>").arg(qtr("Running…"));
            else if (s->error.empty()) html += QStringLiteral("<div style='color:#2a8a3a'>%1</div>").arg(qtr("Ran in %1 ms.", QString::number(s->ms, 'f', 1)));
        }
        if (html != m_shown) {
            m_shown = html;
            m_messages->setHtml(html);
        }
        m_code->setErrorLine(errorLine, s ? QString::fromStdString(s->error) : QString());
        refreshTitle();
    }

    void refreshTitle()
    {
        const Node* n = m_editor ? m_editor->graph().node(m_id) : nullptr;
        if (!n) return;
        const std::string name = n->prop("name");
        const QString kind = scriptSpecOf(*n).js ? qtr("JavaScript Script") : qtr("Python Script");
        const bool pending = m_code->toPlainText().toStdString() != m_applied;
        setWindowTitle((pending ? QStringLiteral("• ") : QString()) + (name.empty() ? kind : QString::fromStdString(name) + QStringLiteral(" — ") + kind));
    }

    QPointer<NodeEditorWindow> m_editor;
    NodeId m_id;
    CodeEditor* m_code = nullptr;
    QCheckBox* m_onChange = nullptr;
    QLabel* m_where = nullptr;
    QTextBrowser* m_messages = nullptr;
    QTimer* m_typing = nullptr;
    std::string m_applied;
    QString m_shown;
    bool m_loading = false;
};

QMap<NodeId, QPointer<ScriptWindow>>& windows()
{
    static QMap<NodeId, QPointer<ScriptWindow>> w;
    return w;
}

}  // namespace

void openScriptWindow(NodeEditorWindow* editor, NodeId id)
{
    const Node* n = editor->graph().node(id);
    if (!n || !isScriptNode(*n)) return;
    QPointer<ScriptWindow>& w = windows()[id];
    if (!w || w->parent() != editor) w = new ScriptWindow(editor, id);
    w->show();
    w->raise();
    w->activateWindow();
}
