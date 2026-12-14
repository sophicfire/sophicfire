// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 51B (docs/commands/batch51_light_bim.md, "51B 实时明细表"): the Schedule panel, a page of the right-hand panels
// (Window > Panels > Schedule). It shows the live area schedule (core/arch/Schedule.h) drawn as the schedule's card in
// the diagram grammar (the same items the exported card has, in the window's light or dark colours): GFA, FAR, coverage,
// site, low headroom, the uses' shares, and the floors stacked as bars; "Show all numbers" adds every floor. Worked out
// again shortly after each change of the document (at the end of every undo step; it only reads what was stored), a
// number that changed is washed in red for a moment with the change written beside it. Above: Site (the selected closed
// curve or flat plate, a 45B lot), Targets (FAR, coverage, GFA, any floor, a use's share, kept in the file) and Export
// (CSV, the card as PNG or SVG).

#include <QElapsedTimer>
#include <QWidget>

#include <functional>
#include <map>
#include <optional>

#include "core/arch/Schedule.h"

class QScrollArea;
class QTimer;
class QToolButton;

namespace dn {
class Document;
}

class ScheduleView;

class SchedulePanel : public QWidget {
    Q_OBJECT
public:
    struct Hooks {
        std::function<void(const QString&)> say;  // a line for the command history
        std::function<QString(const QString& title, const QString& name, const QString& filter)> askSave;  // a file to write
    };
    SchedulePanel(dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);

    // The document changed: worked out again shortly (now when `now`), if the panel is shown; otherwise when it is.
    void documentChanged(bool now = false);
    // A new or opened file: no changes flashed for it.
    void rebase();
    const dn::arch::schedule::Table& table() const { return m_table; }
    bool showingAll() const;
    void setShowingAll(bool on);

    // The actions (also the buttons'): the selected object as the site; the site cleared (found again); the targets
    // window; the exports. False with what was said when it could not.
    bool useSelectedAsSite();
    void clearSite();
    void editTargets();
    bool exportCsv(const QString& path = {});
    bool exportCard(const QString& path = {});  // .png or .svg

    // The card's options as the panel draws it (tests and pictures).
    QImage picture(int width = 300) const;

protected:
    void showEvent(QShowEvent* e) override;
    void changeEvent(QEvent* e) override;

private:
    void recompute();
    void tick();
    void say(const QString& s) const;

    dn::Document& m_doc;
    Hooks m_hooks;
    ScheduleView* m_view = nullptr;
    QScrollArea* m_scroll = nullptr;
    QTimer* m_later = nullptr;
    QTimer* m_anim = nullptr;
    QElapsedTimer m_clock;
    bool m_dirty = true;
    bool m_haveTable = false;
    dn::arch::schedule::Table m_table;
    struct Flashing {
        qint64 at = 0;
        QString delta;
    };
    std::map<std::string, Flashing> m_flashing;
    friend class ScheduleView;
};
