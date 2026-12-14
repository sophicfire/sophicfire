// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72A (docs/commands/batch72_node_ecosystem.md, "72A 用节点图做界面"): a node graph's own window (core/NodeUi.h).
// The layout kept in the graph is built into widgets: columns, tabs and folding groups; sliders, number boxes,
// drop-downs, toggles, colours, files, "use the selected objects" and buttons; numbers, text, tables, small charts and a
// small 3-D view of the results. Changing a control sets the graph's input and computes the graph again (on a copy of the
// graph the window owns), and the read-outs follow. "Edit layout" shows the layout editor beside it: the items as a tree,
// add an input, a result or a container, remove, move up and down, a label and the other fields as JSON, auto layout.
// As a node tool's panel (card 71F) the "Add to model" button runs the tool's command with the panel's values.

#include <QPointer>
#include <QWidget>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/NodeTools.h"
#include "core/NodeUi.h"
#include "core/nodes/NodeGraph.h"

class QLabel;
class QPlainTextEdit;
class QPushButton;
class QLineEdit;
class QScrollArea;
class QSplitter;
class QTreeWidget;
class QVBoxLayout;

class NodeUiWindow : public QWidget {
public:
    struct Hooks {
        // The model Pick from Model reads (may be empty: no model).
        std::function<const dn::Document*()> model;
        // The lasting ids ("{...}") of the objects selected in the model (a pick control's "Use Selected").
        std::function<std::vector<std::string>()> selectedObjects;
        // "Add to model" for a graph: these nodes' results added to the model as one undo step; how many objects.
        std::function<int(const dn::nodes::Graph& graph, const std::vector<dn::nodes::NodeId>& nodes)> bake;
        // A tool's panel: runs this command line on these objects (selected first); empty: none.
        std::function<void(const QString& line, const std::vector<std::string>& objects)> runTool;
        // The layout was edited: the graph's text with it, to keep (the node editor's graph, the file, the tool).
        std::function<void(const std::string& graphText)> layoutEdited;
        // A file for a file control (empty: cancelled); default: the system's file dialog.
        std::function<QString(const QString& filter, bool save, const QString& now)> chooseFile;
        // A colour for a colour control (invalid: cancelled); default: the system's colour dialog.
        std::function<QColor(const QColor& now)> chooseColour;
        std::function<void(const QString&)> say;  // a line for the command history (may be empty)
        // Card 77J: a control changed node `node` of the window's graph (its values and props now): the editor's graph takes
        // it (a window opened from the editor writes back; tools and files leave it empty).
        std::function<void(const dn::nodes::Node& node)> valueEdited;
    };

    // The window on its own copy of a graph. A graph without a layout gets the auto layout (not stored until edited).
    NodeUiWindow(const dn::nodes::Graph& graph, Hooks hooks, QWidget* parent = nullptr);
    ~NodeUiWindow() override;

    // As a node tool's panel: "Add to model" runs the tool (its options from the panel's controls, its first geometry
    // input's objects selected first).
    void setTool(const dn::nodetools::NodeTool& tool);
    const dn::nodetools::NodeTool* tool() const { return m_tool ? &*m_tool : nullptr; }

    dn::nodes::Graph& graph() { return *m_graph; }
    const dn::nodeui::Layout& layout() const { return m_layout; }
    bool layoutStored() const { return m_stored; }
    // A new layout: built into widgets, stored in the graph and handed to layoutEdited.
    void setLayout(const dn::nodeui::Layout& l);
    void autoLayout();

    // Computes what is dirty and shows the results; how many passes so far. Card 77J: on a thread of its own (a copy of
    // the graph), the window kept responsive meanwhile (it returns when the pass is done); the Stop button (stop()) ends it
    // early, keeping the nodes done. A control changed meanwhile stops the pass and computes again with the change.
    void compute();
    int computeCount() const { return m_computes; }
    void stop();
    bool computing() const { return m_computing; }
    bool lastStopped() const { return m_lastStopped; }

    // ---- as a person uses it (also tests and the control channel)
    // Sets a control as if it were changed in the window: the graph computes and the read-outs follow.
    bool setValue(const QString& id, const QString& value, QString* why = nullptr);
    // The value a control shows now / an output's text now.
    QString shownValue(const QString& id) const;
    QString shownOutput(const QString& id) const;
    // A pick control takes the objects selected in the model.
    bool useSelected(const QString& id, QString* why = nullptr);
    // A button clicked (press: held down, computed, let go, computed).
    bool click(const QString& id, QString* why = nullptr);
    // The widget made for an item (null when none: an unknown id, a tab inside a closed group ...).
    QWidget* widgetOf(const QString& id) const;
    // A tab shown (by the tab's id).
    bool showTab(const QString& id);
    // A group folded or opened.
    bool foldGroup(const QString& id, bool collapsed);
    // The 3-D views' pictures (tests: something is drawn).
    QImage viewImage(const QString& id) const;

    // ---- the layout editor
    void setEditing(bool on);
    bool editing() const;
    QTreeWidget* editorTree() const { return m_tree; }

private:
    void build();
    QWidget* buildItem(const dn::nodeui::Item& it, QWidget* parent);
    void refreshOutputs();
    void refreshControls();
    void changed(const dn::nodeui::Item& it, const QString& value);
    void runButton(const dn::nodeui::Item& it);
    void storeLayout();
    void fillTree();
    QString selectedId() const;
    void editorAdd(const dn::nodeui::Item& it);
    void editorRemove();
    void editorMove(int by);
    void editorApplyFields();
    void status(const QString& s);
    QImage drawView(const dn::nodeui::Item& it, int size) const;

    std::unique_ptr<dn::nodes::Graph> m_graph;
    Hooks m_hooks;
    std::optional<dn::nodetools::NodeTool> m_tool;
    dn::nodeui::Layout m_layout;
    bool m_stored = false;
    int m_computes = 0;
    bool m_filling = false;  // widgets being filled from the graph: their signals are not edits
    QScrollArea* m_scroll = nullptr;
    QWidget* m_body = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_editButton = nullptr;
    QPushButton* m_runButton = nullptr;  // a tool's panel without an "Add to model" button of its own
    QPushButton* m_stopButton = nullptr;  // card 77J
    bool m_computing = false, m_again = false, m_lastStopped = false;
    std::shared_ptr<std::atomic<bool>> m_cancel;  // the pass running now (shared with its thread)
    QWidget* m_editor = nullptr;
    QTreeWidget* m_tree = nullptr;
    QLineEdit* m_label = nullptr;
    QPlainTextEdit* m_fields = nullptr;
    std::map<std::string, QPointer<QWidget>> m_widgets;  // by item id
    std::map<std::string, QImage> m_viewImages;
};
