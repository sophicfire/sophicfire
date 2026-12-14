// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 71C (docs/commands/batch71_blender_unreal.md, "71C 调整上一步"): the small panel beside the command line that lists
// the values of the step just done (counts, radii, distances, switches) and runs it again when one is changed
// (core/AdjustLast.h). Hidden while there is nothing to adjust: no step yet, a command running, the step superseded by
// another change, or a command that cannot run again with the same input.

#include <QFrame>
#include <QString>

#include <functional>

class QGridLayout;
class QLabel;

namespace dn {
class AdjustLast;
}

class AdjustLastPanel : public QFrame {
public:
    AdjustLastPanel(dn::AdjustLast& adjust, std::function<void(const QString&)> say, QWidget* parent = nullptr);
    // Shown with the last step's values, or hidden; the rows are made again only when the step changed.
    void refresh();
    // A value changed as if typed in its box (tests, pictures): false when the panel has no such value.
    bool editValue(const QString& key, const QString& value);
    // The value a box shows (empty when there is none).
    QString shownValue(const QString& key) const;
    // Called after a value was changed (the window draws again).
    void onAdjusted(std::function<void()> f) { m_adjusted = std::move(f); }

private:
    void build();
    void commit(const QString& key, const QString& value);
    dn::AdjustLast& m_adjust;
    std::function<void(const QString&)> m_say;
    std::function<void()> m_adjusted;
    QLabel* m_title = nullptr;
    QWidget* m_rows = nullptr;
    QGridLayout* m_grid = nullptr;
    unsigned long m_shownRevision = ~0ul;
    std::string m_shownName;
    bool m_closed = false;  // closed by its button until the next step
};
