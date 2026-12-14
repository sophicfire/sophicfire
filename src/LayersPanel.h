// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Layers panel (docs/commands/layers_panel.md): the model's layers, with their switches, made
// current, renamed, recoloured, added and deleted; every change one undo step.

#include <functional>
#include <set>
#include <string>
#include <vector>

#include <QWidget>

#include "core/Document.h"

class QLineEdit;
class QMenu;
class QSettings;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

class LayersPanel : public QWidget {
public:
    // `say` puts a line in the command history (refusals and the like).
    LayersPanel(dn::Document& doc, std::function<void(const QString&)> say, QWidget* parent = nullptr);
    // Shows the layers again if they changed (call after every change of the model).
    void refresh();
    // Runs a layer change as one undo step (or as part of the running command's step).
    void edit(const std::function<void()>& change);
    // Column of each switch in the list.
    enum Column { Name = 0, Current = 1, On = 2, Lock = 3, Colour = 4, Linetype = 5 };
    QTreeWidget* tree() const { return m_tree; }
    // What the panel would do on a click in that column of that layer's row (for tests and scripts).
    void clicked(int layer, int column);
    void newLayer();
    void deleteLayer(int layer);
    // The selected layers (or the current row's) and their sublayers; asks first when objects are on them (修正 2026-11-19).
    void deleteSelectedLayers();
    // Selects the objects on that layer (the row menu's Select Objects), then hands the keys back to the window so
    // Delete deletes those objects, not the layer (修正 2026-11-23).
    void selectObjectsOn(int layer);
    // What the window does after Select Objects: the keys back to the command line.
    void setOnObjectsSelected(std::function<void()> f) { m_objectsSelected = std::move(f); }
    // The layer picked in the list (-1: none).
    int selectedLayer() const;
    // HighlightObjectLayers (docs/commands/layer_tools.md): these layers' rows picked, the layers they sit in opened and
    // the first scrolled to (the search cleared when it hid one).
    void highlightLayers(const std::vector<int>& layers);
    // How the panel runs a command with options (DupLayer, OneLayerOn ... from its menu and buttons); without it those
    // entries are not offered.
    void setRunCommand(std::function<void(const QString& name, const QString& args)> run) { m_run = std::move(run); }

    // ---- card B-B (docs/commands/buttons_finish.md): the buttons that were grey placeholders.
    // New Sublayer, Move Up, Move Down, Move To Parent on the layer picked in the list (else the current one). With a
    // command runner they run the commands NewSublayer, MoveLayerUp, MoveLayerDown, MoveLayerToParent (the command line
    // shows them, MCP can do the same); without one the same change is made here (core/LayerTools), one undo step.
    void newSublayer();
    void moveSelected(int step);  // -1 up, +1 down, among the layers in the same layer
    void moveSelectedToParent();
    // Filter: which layers the list shows (with the search; a layer's parents stay shown so it has its place).
    enum class Filter { All, On, Off, Locked, Unlocked, WithObjects, Empty, Current };
    void setFilter(Filter f);
    Filter currentFilter() const { return m_filter; }
    // Columns: the switch columns (Current, On, Lock, Colour, Linetype) shown or hidden; the name always shows.
    void setColumnShown(int column, bool shown);
    bool columnShown(int column) const;
    // Card 36C (docs/commands/batch36_gaps.md): the Filter and Columns choices kept between sessions. The panel reads
    // and writes them in the settings given (the window passes the program's; tests a file of their own) and calls
    // `changed` whenever the user picks another filter or column, so the window writes them back.
    void restoreChoices(const QSettings& s);
    void saveChoices(QSettings& s) const;
    void setOnChoicesChanged(std::function<void()> changed) { m_choicesChanged = std::move(changed); }
    // Options: expand or fold every layer, and scroll to the current layer.
    void expandAllLayers(bool expand);
    void showCurrentLayer();
    // The panel's own buttons, and how many of them do nothing yet (the status bar's count).
    int buttonCount() const { return int(m_buttons.size()); }
    int buttonsNotWorking() const;

protected:
    // Delete / Backspace while the list has the keys: the list's own, not also the window's (修正 2026-11-23).
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void rebuild();
    void filter();
    bool passesFilter(int layer) const;
    void fillFilterMenu(QMenu* menu);
    void fillColumnsMenu(QMenu* menu);
    void fillOptionsMenu(QMenu* menu);
    // A layer change by its command when there is a runner, else `here`; the moved layer stays picked in the list.
    void runOrDo(const QString& command, const std::function<void()>& here);
    int layerOf(const QTreeWidgetItem* item) const;
    QString fullName(int layer) const;

    dn::Document& m_doc;
    std::function<void(const QString&)> m_say;
    std::function<void(const QString&, const QString&)> m_run;
    QTreeWidget* m_tree = nullptr;
    QLineEdit* m_search = nullptr;
    std::vector<dn::Layer> m_shown;  // what the list shows (to rebuild only when it changes)
    int m_shownCurrent = -1;
    bool m_building = false;
    Filter m_filter = Filter::All;
    std::set<std::string> m_folded;  // names of the layers folded in the list (kept when the list is built again)
    std::vector<QToolButton*> m_buttons;
    std::function<void()> m_choicesChanged;  // card 36C
    std::function<void()> m_objectsSelected;
};
