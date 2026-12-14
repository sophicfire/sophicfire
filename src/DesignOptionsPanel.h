// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 51C (docs/commands/batch51_light_bim.md, "51C 设计选项"): the Design Options panel, a page of the right-hand
// panels, and the comparison window it opens. The panel: the option group, its options (a click makes one primary;
// the primary one marked), Add Selected, Take Out, New Option, Work In, the comparison table (an option a column, the
// change from the primary under each number), Side by Side and Comparison Image, Export CSV, Accept and Delete Option
// (both asked first). The comparison window: the options side by side drawn by the active viewport (its camera and
// display mode, an option alone in each tile), or the comparison sheet in a diagram style (core/DesignOptions.h), with
// export. The panel knows nothing of the window: it reads the document and works through hooks.

#include <QImage>
#include <QWidget>

#include <functional>
#include <string>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QScrollArea;
class QTableWidget;
class QTimer;

namespace dn {
class Document;
}

class DesignOptionsPanel : public QWidget {
    Q_OBJECT
public:
    struct Hooks {
        // Runs an edit as one undo step named `step` (a running command is ended first); the window redraws.
        std::function<void(const QString& step, const std::function<void(dn::Document&)>& edit)> edit;
        std::function<void(const QString&)> say;
        // Opens the comparison window on a group: 0 side by side, 1 the comparison sheet.
        std::function<void(const QString& group, int mode)> compare;
        // Asks the user (Yes / No); true: yes.
        std::function<bool(const QString& title, const QString& text)> ask;
    };
    DesignOptionsPanel(const dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);
    // Reads the document again (after every change; cheap when nothing it shows changed).
    void refresh();
    QString group() const;
    void setGroup(const QString& group);
    // Tests and MCP: the option rows as shown, the table's cell text.
    QListWidget* options() const { return m_options; }
    QTableWidget* table() const { return m_table; }
    // The option the list has picked (empty: none).
    QString pickedOption() const;

private:
    void build();
    void fillTable();
    void addSelected();
    void takeOut();
    void newOption();
    void workIn();
    void acceptPicked();
    void deletePicked();
    void exportCsv();
    void newGroup();

    const dn::Document& m_doc;
    Hooks m_h;
    QComboBox* m_group = nullptr;
    QListWidget* m_options = nullptr;
    QTableWidget* m_table = nullptr;
    QLabel* m_empty = nullptr;
    QLabel* m_hint = nullptr;
    QWidget* m_body = nullptr;
    std::string m_shownKey;  // what was last shown (the set and the counts): refresh skips work when unchanged
    bool m_filling = false;
};

// The comparison window.
class DesignOptionsCompare : public QWidget {
    Q_OBJECT
public:
    struct Hooks {
        // The options of the group side by side: a picture of `tileWidth` pixels a tile (empty and `why` when it cannot).
        std::function<QImage(const QString& group, int tileWidth, QString* why)> sideBySide;
        // The comparison sheet in a style (id; empty: the default) and a view (0 axonometric, 1 plan, 2 the active
        // viewport's direction), as a picture and written to a file by extension (.png .svg .pdf).
        std::function<QImage(const QString& group, const QString& style, int view, QString* why)> sheet;
        std::function<bool(const QString& group, const QString& style, int view, const QString& path, QString* why)> writeSheet;
        // The camera of the active viewport as a key (changes when it turns): side by side follows the view.
        std::function<QString()> cameraKey;
        // A tile clicked (side by side): makes that option primary.
        std::function<void(const QString& group, int option)> pick;
        std::function<QStringList()> styles;  // ids, built in and the user's
    };
    DesignOptionsCompare(const dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);
    void showGroup(const QString& group, int mode);
    void refresh();
    // After a document change: drawn again a moment later (several changes once).
    void documentChanged();
    QImage picture() const { return m_image; }
    int mode() const;
    QString exportTo(const QString& path);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    const dn::Document& m_doc;
    Hooks m_h;
    QString m_groupName;
    QComboBox* m_mode = nullptr;
    QComboBox* m_style = nullptr;
    QComboBox* m_view = nullptr;
    QScrollArea* m_scroll = nullptr;
    QLabel* m_picture = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_export = nullptr;
    QTimer* m_later = nullptr;
    QTimer* m_follow = nullptr;
    QString m_lastCamera;
    QImage m_image;
    int m_tileWidth = 360;
    int m_tiles = 0;
};
