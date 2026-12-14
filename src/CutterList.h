// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card DCUT-LIST (docs/commands/draw_cut.md, "DCUT-LIST"): the Cutters list at the bottom of the DrawCut panel, so many
// cutters stay easy to find, each shown, hidden, switched off and on by itself.
//
// - What it lists: with objects selected, the cutters of those objects (a selected cutter stands for the cutters of what it
//   cuts, so clicking rows keeps the list as it is); with nothing selected, every cutter in the scene. Grouped by the
//   object they cut (a group row: its name and how many cuts), the cutters that cut nothing last (dn::cutterRows).
// - A row: the cutter's name, its shape and mode ("Circle · Cut"), an eye (the cutter object, its red frame, shown or
//   hidden; the cut stays) and a switch (the cut on or off: off, the object is as if not cut and the cutter is kept). A
//   hidden frame dims the row's name; a cut switched off strikes it through and greys its switch.
// - A click on a row selects that cutter and frames it in the view (the view's direction kept); Shift / Cmd add rows. A
//   click on a group row selects the object it cuts. Right click: Rename, Duplicate, Delete, Apply this cut, Select the cut
//   object.
// - Every change is a command line (EditCutters Cutters=#id Cut=Off | Frame=Hide | Name="..." | Duplicate | Delete,
//   ApplyCutters Cutters=#id), so it is one undo step, in the action log and open to AI clients.
// - It follows the document: refresh() is called on the document's change notices (the window calls it while the panel
//   shows); the rows are worked out in one pass and, when the same cutters are listed, only the rows that changed are
//   touched (no rebuild on every change).
#include <functional>
#include <vector>

#include <QString>
#include <QStringList>
#include <QWidget>

#include "core/DrawCut.h"

class QLabel;
class QTreeWidget;
class QTreeWidgetItem;

namespace dn {
class Document;
}

class CutterListWidget : public QWidget {
public:
    struct Hooks {
        // A command line to run (the command's name and its words).
        std::function<void(const QString& command, const QString& args)> run;
        // Rows clicked: these cutters selected and framed in the view.
        std::function<void(const std::vector<dn::ObjectId>& cutters)> pick;
        // A group row clicked or "Select the cut object": these objects selected.
        std::function<void(const std::vector<dn::ObjectId>& objects)> selectObjects;
    };
    CutterListWidget(dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);

    // The rows worked out again from the document (what is selected says which).
    void refresh();

    // ---- tests and the control channel (drawcut_ui list)
    const std::vector<dn::CutterRow>& rows() const { return m_rows; }
    // A row's texts as shown: "<name> | <kind> | shown|hidden | on|off" (group rows "# <target> | <n> cuts").
    QStringList rowTexts() const;
    QString titleText() const;
    bool clickRow(dn::ObjectId cutter, bool extend = false);  // as a click on the row's name
    bool clickGroup(dn::ObjectId target);
    bool clickEye(dn::ObjectId cutter);
    bool clickCut(dn::ObjectId cutter);
    // A context-menu entry ("Rename", "Duplicate", "Delete", "Apply", "SelectTarget") on these cutters; Rename takes `text`.
    bool menuAction(const QString& action, const std::vector<dn::ObjectId>& cutters, const QString& text = {});
    // The cutters whose rows are selected in the list.
    std::vector<dn::ObjectId> selectedRows() const;
    double lastRefreshMs() const { return m_lastMs; }
    int rebuilds() const { return m_rebuilds; }
    QTreeWidget* tree() const { return m_tree; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum Column { Name, Kind, Eye, Cut };
    void rebuild();
    void fillRow(QTreeWidgetItem* it, const dn::CutterRow& r);
    void fillGroup(QTreeWidgetItem* it, const dn::CutterRow& first, int count);
    void syncSelection();
    void showMenu(const QPoint& at);
    void userSelectionChanged();
    QTreeWidgetItem* itemOf(dn::ObjectId cutter) const;
    static QString idWords(const std::vector<dn::ObjectId>& ids);

    dn::Document& m_doc;
    Hooks m_hooks;
    QLabel* m_title = nullptr;
    QTreeWidget* m_tree = nullptr;
    std::vector<dn::CutterRow> m_rows;
    std::vector<std::pair<dn::ObjectId, dn::ObjectId>> m_keys;  // (target, cutter) per row: the same list, rows updated in place
    std::vector<dn::ObjectId> m_scope;  // the selection the rows are of (empty: all)
    bool m_hasScope = false;
    bool m_all = true;
    bool m_filling = false;
    dn::ObjectId m_renaming = 0;
    double m_lastMs = 0;
    int m_rebuilds = 0;
};
