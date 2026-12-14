// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of blocks (docs/commands/blocks.md: the Blocks panel, the BlockEdit bar) and of the selection
// filter (docs/commands/select_more.md: the Filter button, its panel, the setting kept between runs).
#include "MainWindow.h"
#include "Language.h"

#include "BlocksPanel.h"
#include "SelectionFilterPanel.h"
#include "ViewportWidget.h"
#include "core/Blocks.h"
#include "core/PickMode.h"  // card 77R
#include "core/SelectionFilter.h"

#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QToolButton>

namespace {
const QString kFilterKey = QStringLiteral("selection/filterOff");  // the kinds turned off, by name
}

void MainWindow::installBlockAndFilterHooks()
{
    m_selFilter = dn::filterFromOffNames(QSettings().value(kFilterKey).toString().toStdString());
    m_runner.setSelectionFilterHooks([this] { return m_selFilter; }, [this](unsigned f) { setSelectionFilter(f); },
                                     [this] { showSelectionFilterPanel(); });
    // The Filter button of the status bar (one of the layout's toggles): it opens the panel instead of toggling.
    for (QToolButton* b : statusBar()->findChildren<QToolButton*>())
        if (b->text() == qtr(QStringLiteral("Filter"))) m_filterButton = b;
    if (m_filterButton) {
        m_filterButton->setCheckable(false);
        connect(m_filterButton, &QToolButton::clicked, this, [this] { showSelectionFilterPanel(); });
    }
    updateFilterButton();
    // BlockEdit's bar, at the right end of the status bar (shown only while a block is being edited).
    m_blockEditBar = buildBlockEditBar();
    statusBar()->addPermanentWidget(m_blockEditBar);
    refreshBlocks();
}

QWidget* MainWindow::buildBlockEditBar()
{
    auto* bar = new QWidget;
    bar->setObjectName(QStringLiteral("BlockEditBar"));
    bar->setStyleSheet(QStringLiteral("#BlockEditBar { background: #ffe9a8; border: 1px solid #e0b830; border-radius: 4px; }"));
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(8, 1, 4, 1);
    h->setSpacing(6);
    m_blockEditLabel = new QLabel(bar);
    h->addWidget(m_blockEditLabel);
    auto* done = new QPushButton(qtr("Done"), bar);
    done->setToolTip(qtr("Put the changes into the block: every instance follows (BlockEditClose)"));
    auto* discard = new QPushButton(qtr("Discard"), bar);
    discard->setToolTip(qtr("Leave the block as it was (BlockEditClose Discard)"));
    for (QPushButton* b : {done, discard}) {
        b->setAutoDefault(false);
        b->setFocusPolicy(Qt::NoFocus);
        h->addWidget(b);
    }
    connect(done, &QPushButton::clicked, this, [this] { m_runner.start("BlockEditClose"); });
    connect(discard, &QPushButton::clicked, this, [this] { m_runner.start("BlockEditClose", "Discard"); });
    bar->setVisible(false);
    return bar;
}

void MainWindow::refreshBlocks()
{
    if (m_blocksPanel) m_blocksPanel->refresh();
    if (!m_blockEditBar) return;
    const auto& edit = m_doc.blockEdit();
    m_blockEditBar->setVisible(edit.has_value());
    if (edit) {
        const dn::BlockDefinition* b = m_doc.block(edit->block);
        m_blockEditLabel->setText(qtr("Editing block “%1”").arg(b ? QString::fromStdString(b->name) : QString()));
        m_blockEditBar->setMinimumWidth(m_blockEditBar->sizeHint().width());  // never squeezed by the status bar's text
    }
}

unsigned MainWindow::pickKinds() const
{
    const bool asked = m_runner.active() && m_runner.prompt().selectObjects;
    const unsigned step = asked ? m_runner.prompt().selectKinds : dn::SelectAnyKind;
    // Card 77R: the Point, Edge and Face modes say what a click picks on its own; a command asking for objects still gets
    // them (Move, BooleanUnion ... with solids). Of a SubD it gets the parts, as before (subdPartClick).
    if (asked && !(m_selFilter & dn::kObjectKinds) && (m_selFilter & (dn::SelectSubDVertices | dn::SelectSubDEdges | dn::SelectSubDFaces)))
        return step & ~unsigned(dn::SelectSubD);
    return dn::filteredKinds(step, m_selFilter);
}

bool MainWindow::controlPointsTaken() const
{
    return (m_selFilter & dn::SelectControlPoints) || dn::subdModeOf(m_selFilter) == dn::SubDMode::Vertex;
}

void MainWindow::setSelectionFilter(unsigned filter)
{
    if (filter == m_selFilter) return;
    m_selFilter = filter;
    m_filterHintShown = false;  // a new filter: a click it takes nothing from is worth saying again
    QSettings s;
    if (dn::filterActive(filter)) s.setValue(kFilterKey, QString::fromStdString(dn::filterOffNames(filter)));
    else s.remove(kFilterKey);
    updateFilterButton();
    if (m_filterPanel) m_filterPanel->refresh();
    subdModeChanged();  // the pick mode shown (docs/commands/subd_keys_modes.md)
}

void MainWindow::updateFilterButton()
{
    if (!m_filterButton) return;
    const bool on = dn::filterActive(m_selFilter);
    m_filterButton->setStyleSheet(on ? QStringLiteral("QToolButton { background: #ffd54a; border-radius: 4px; font-weight: bold; padding: 0 6px; }")
                                     : QString());
    m_filterButton->setToolTip(on ? qtr("Selection filter on: %1 can be picked. Click to change.")
                                        .arg(QString::fromStdString(dn::filterText(m_selFilter)))
                                  : qtr("Selection filter: everything can be picked. Click to choose kinds."));
}

void MainWindow::showSelectionFilterPanel()
{
    if (!m_filterPanel) m_filterPanel = new SelectionFilterPanel([this] { return m_selFilter; }, [this](unsigned f) { setSelectionFilter(f); }, this);
    m_filterPanel->refresh();
    m_filterPanel->adjustSize();
    // Above the Filter button (or the window's lower left when there is none).
    QPoint at = m_filterButton ? m_filterButton->mapToGlobal(QPoint(0, 0)) : mapToGlobal(QPoint(20, height() - 40));
    at.ry() -= m_filterPanel->sizeHint().height() + 4;
    m_filterPanel->move(at);
    m_filterPanel->show();
}

void MainWindow::filterHint(dn::ObjectId id)
{
    if (const dn::Object* o = id && !m_runner.active() ? m_doc.find(id) : nullptr) {
        const std::string hint = dn::pickModeHint(dn::subdModeOf(m_selFilter), *o->geometry);
        if (!hint.empty()) {
            say(QString::fromStdString(hint));
            return;
        }
    }
    if (m_filterHintShown || !dn::filterActive(m_selFilter)) return;
    m_filterHintShown = true;
    say(qtr("The selection filter is on (%1 can be picked), so that was passed over. Click Filter in the "
                       "status bar to change it, or run SelectionFilterNone.")
            .arg(QString::fromStdString(dn::filterText(m_selFilter))));
}
