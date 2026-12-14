// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The selection filter's small panel (docs/commands/select_more.md, SelectionFilter): a tick for each kind of object,
// popped up from the status bar's Filter button. Each change is applied at once.

#include <QFrame>

#include <functional>
#include <vector>

class QCheckBox;

class SelectionFilterPanel : public QFrame {
public:
    // `get` reads the filter (SelectKind bits), `set` changes it.
    SelectionFilterPanel(std::function<unsigned()> get, std::function<void(unsigned)> set, QWidget* parent = nullptr);
    // The ticks set from the filter.
    void refresh();
    // For tests: the tick of the kind named so ("Curves"), clicked.
    bool toggle(const QString& kind);
    bool isOn(const QString& kind) const;

private:
    std::function<unsigned()> m_get;
    std::function<void(unsigned)> m_set;
    std::vector<std::pair<unsigned, QCheckBox*>> m_boxes;
};
