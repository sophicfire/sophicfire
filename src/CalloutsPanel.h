// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39I2 (docs/commands/callout.md §9): the Callouts panel, a page of the right-hand panels. Three parts, top to
// bottom: New (while the Callout command runs: kind, scope, the cage's and prism's options, the step, the text, Done and
// Cancel), the selected callout (its text, kind, done, scope in words, region buttons, the user's and the AI's words with
// a reply, delete), and the list of all callouts (filters, show / hide, delete done). The badges are drawn as in the
// viewports (drawCalloutBadge). The panel knows nothing of the window: it reads the document and works through hooks;
// the command's options stay on the command line, both ways.

#include <QJsonObject>
#include <QWidget>

#include <functional>

#include "core/Callouts.h"

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QVBoxLayout;

namespace dn {
class Document;
}

class CalloutsPanel : public QWidget {
    Q_OBJECT
public:
    // The Callout command as it runs (from its prompt).
    struct Command {
        bool running = false;
        QString hint;  // the step, in the interface's language (the prompt's words)
        dn::CalloutKind kind = dn::CalloutKind::Change;
        QString scope = QStringLiteral("Face");  // the Scope option's value
        bool scopeOpen = true;                   // nothing clicked yet: the scope may still change
        int points[3] = {2, 2, 2};               // Box: control points each way
        int degree = 1;
        bool alignFace = false;  // Box, Prism: on the clicked face's plane
        bool canFinish = false;  // something picked: Done puts the callout
        bool operator==(const Command& o) const
        {
            return running == o.running && hint == o.hint && kind == o.kind && scope == o.scope && scopeOpen == o.scopeOpen &&
                   points[0] == o.points[0] && points[1] == o.points[1] && points[2] == o.points[2] && degree == o.degree &&
                   alignFace == o.alignFace && canFinish == o.canFinish;
        }
    };
    struct Hooks {
        std::function<void()> startNew;                    // run Callout
        std::function<void(const QString&)> option;        // an option typed to the command ("Kind=Keep")
        std::function<void(const QString&)> finish;        // Done: the callout put with this text
        std::function<void()> cancel;                      // the command given up
        std::function<void(const QString&)> draftEdited;   // the text typed here (the view's field follows)
        std::function<void(int, bool)> select;             // a callout picked (0: none); true: the view turned to it
        std::function<void(int, const char*, std::function<void(dn::Callout&)>)> change;  // one undo step, named
        std::function<void(int)> editRegion, toPoints, selectScope, bubbleBack, remove;
        std::function<void(int, const QString&)> reply;    // the user's words added to its conversation
        std::function<void(bool)> setShown;                // callouts shown in the viewports or not
        std::function<QString()> sendToAi;                 // the request for the AI client copied; what to tell the user
        std::function<void()> deleteDone;
    };

    CalloutsPanel(const dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);

    void setCommand(const Command& c);
    const Command& command() const { return m_cmd; }
    void setSelected(int number);  // from the viewports (a badge clicked) or the list
    int selected() const { return m_selected; }
    void setShown(bool on);
    // The document changed (callouts or objects): shown again when it matters (while the panel shows).
    void refresh();
    // The command's text, typed here or in the view's field.
    void setDraft(const QString& text);
    QString draft() const;
    bool draftFocused() const;
    void setReplyText(const QString& text);  // tests and pictures
    void setSelectedText(const QString& text);  // tests: typed into the selected one's text and left (one undo step)
    void setFilter(int status, int kinds);   // tests and pictures: 0 all, 1 open, 2 done; kinds a bit each
    // What the panel shows, for tests: its parts, the list, the conversation, and where each control is (in `in`).
    QJsonObject state(const QWidget* in) const;

protected:
    void changeEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    void build();
    void restyle();
    void fillNew();
    void fillSelected();
    void fillList();
    void commitText();
    QString scopeSummary(const dn::Callout& c) const;

    const dn::Document& m_doc;
    Hooks m_hooks;
    Command m_cmd;
    int m_selected = 0;
    bool m_shown = true;
    int m_status = 0;    // list filter: 0 all, 1 open, 2 done
    int m_kinds = 7;     // list filter: change 1, keep 2, ask 4
    unsigned m_listVersion = 0, m_selVersion = 0;
    unsigned long m_selChanges = 0;
    int m_selFor = -1;
    bool m_filling = false;
    bool m_dirty = true;

    QLabel* m_count = nullptr;
    QPushButton* m_newButton = nullptr;
    // New
    QWidget* m_new = nullptr;
    QWidget* m_kindRow = nullptr;
    QWidget* m_scopeRow = nullptr;
    QLabel* m_scopeName = nullptr;
    QWidget* m_cageRow = nullptr;
    QSpinBox* m_points[3] = {};
    QWidget* m_alignRow = nullptr;
    QLabel* m_hint = nullptr;
    QPlainTextEdit* m_draft = nullptr;
    QPushButton* m_done = nullptr;
    QPushButton* m_cancel = nullptr;
    // Selected
    QWidget* m_sel = nullptr;
    QWidget* m_selBadge = nullptr;
    QLabel* m_selTitle = nullptr;
    QLabel* m_selAuthor = nullptr;
    QWidget* m_selKindRow = nullptr;
    QPlainTextEdit* m_selText = nullptr;
    QLabel* m_selScope = nullptr;
    QPushButton* m_editRegion = nullptr;
    QPushButton* m_toPoints = nullptr;
    QPushButton* m_selectScope = nullptr;
    QPushButton* m_bubbleBack = nullptr;
    class QGridLayout* m_regionGrid = nullptr;
    QWidget* m_talk = nullptr;
    QVBoxLayout* m_talkBox = nullptr;
    QLineEdit* m_reply = nullptr;
    QPushButton* m_replySend = nullptr;
    QPushButton* m_delete = nullptr;
    // List
    QWidget* m_filterRow = nullptr;
    QListWidget* m_list = nullptr;
    QLabel* m_empty = nullptr;
    QPushButton* m_showToggle = nullptr;
    QPushButton* m_deleteDone = nullptr;
    QPushButton* m_sendAi = nullptr;
    class QLabel* m_sendNote = nullptr;
    std::vector<QWidget*> m_headings;
};
