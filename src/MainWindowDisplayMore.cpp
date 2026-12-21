// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// More display modes and the shading commands in the window (docs/commands/display_modes_more.md): Technical, Artistic
// and Rendered for the active viewport or all of them; Raytraced answered (not made); Shade, Shadeallviewports,
// ShadeSelected, FlatShade, RefreshShade; and the Display panel (Toggledisplaypanel, DisplayOptions, DisplayProperties).
// Display modes belong to the viewports, not the document: none of these is an undo step.
#include "MainWindow.h"
#include "Language.h"

#include <QAction>
#include <QActionGroup>
#include <QHash>
#include <QStackedWidget>
#include <QToolBar>

#include "DisplayPanel.h"
#include "PlaceholderIcon.h"
#include "ViewportWidget.h"
#include "core/Meshing.h"

bool MainWindow::runDisplayMoreCommand(const QString& id)
{
    using Mode = ViewportWidget::DisplayMode;
    static const QHash<QString, std::pair<Mode, bool>> modes = {
        {QStringLiteral("view.technical"), {Mode::Technical, false}},
        {QStringLiteral("display.technicaldisplaymode"), {Mode::Technical, false}},
        {QStringLiteral("display.setallviewportsto_technicaldisplaymode"), {Mode::Technical, true}},
        {QStringLiteral("view.artistic"), {Mode::Artistic, false}},
        {QStringLiteral("display.artisticdisplaymode"), {Mode::Artistic, false}},
        {QStringLiteral("display.setallviewportsto_artisticdisplaymode"), {Mode::Artistic, true}},
        {QStringLiteral("view.rendered"), {Mode::Rendered, false}},
        {QStringLiteral("display.renderedviewportdisplaymode"), {Mode::Rendered, false}},
        {QStringLiteral("display.setallviewportsto_rendereddisplaymode"), {Mode::Rendered, true}},
        {QStringLiteral("view.balloon"), {Mode::Balloon, false}},  // batch 18, docs/commands/balloon.md: BalloonDisplay
    };
    if (const auto it = modes.find(id); it != modes.end()) {
        const auto [mode, all] = it.value();
        if (all) {
            for (auto* vp : m_viewports) vp->setDisplayMode(mode);
        } else if (auto* vp = activeViewport()) {
            vp->setDisplayMode(mode);
        }
        if (m_displayPanel) m_displayPanel->refresh();
        return true;
    }
    if (id == u"view.raytraced" || id.startsWith(u"display.raytraced") || id == u"display.setallviewportsto_raytraceddisplaymode") {
        // Not made: there is no ray-traced display mode (the Render Window and AI Render make pictures). The view stays as it is.
        say(qtr("Raytraced: Sophicfire has no ray-traced display mode; use the Rendered display mode, the Render Window, or set up a view and make the picture with AI"));
        return true;
    }
    if (id == u"view.shade") {
        // Shaded for a while; Shade again goes back to the mode before.
        ViewportWidget* vp = activeViewport();
        if (!vp) return true;
        const bool on = vp->toggleShade();
        say(on ? qtr("Shade: %1 shaded for now (Shade again goes back to the display mode before)", vp->title())
               : qtr("Shade: %1 back to %2", vp->title(), ViewportWidget::displayModeName(vp->displayMode())));
        if (m_displayPanel) m_displayPanel->refresh();
        return true;
    }
    if (id == u"view.shadeallviewports") {
        // Every viewport shaded for a while, or (when any is) all back.
        bool any = false;
        for (auto* vp : m_viewports) any = any || vp->shadeActive();
        for (auto* vp : m_viewports)
            if (vp->shadeActive() == any) vp->toggleShade();
        say(any ? qtr("Shadeallviewports: every view back to its display mode before") : qtr("Shadeallviewports: every view shaded for now"));
        if (m_displayPanel) m_displayPanel->refresh();
        return true;
    }
    if (id == u"view.shade_selected") {
        // The selected objects shaded in the active (wireframe) view; again, or with nothing selected, off.
        ViewportWidget* vp = activeViewport();
        if (!vp) return true;
        const auto& sel = m_doc.selected();
        if (!vp->shadeSelected().empty() || sel.empty()) {
            const bool was = !vp->shadeSelected().empty();
            vp->setShadeSelected({});
            say(was ? qtr("ShadeSelected: no longer shaded") : qtr("ShadeSelected: select objects first"));
            return true;
        }
        vp->setShadeSelected(std::set<dn::ObjectId>(sel.begin(), sel.end()));
        say(qtr("ShadeSelected: %1 objects shaded for now in %2%3")
                .arg(sel.size())
                .arg(vp->title(), vp->displayMode() == ViewportWidget::DisplayMode::Wireframe ? QString()
                                                                                              : qtr(" (the view is shaded already: it shows in a wireframe view)")));
        return true;
    }
    if (id == u"view.flat_shade") {
        ViewportWidget::setFlatShade(!ViewportWidget::flatShade());
        for (auto* vp : m_viewports) vp->update();
        say(ViewportWidget::flatShade() ? qtr("FlatShade: on (the mesh faces show)") : qtr("FlatShade: off (smooth shading)"));
        if (m_displayPanel) m_displayPanel->refresh();
        return true;
    }
    if (id == u"view.refresh_shade") {
        dn::refreshDisplayMeshes();
        for (auto* vp : m_viewports) vp->update();
        say(qtr("RefreshShade: the display meshes are made again"));
        return true;
    }
    if (id == u"display.toggledisplaypanel" || id == u"view.display_options" || id == u"window.display_properties") {
        if (!m_panels || !m_displayPanel) return true;
        // Toggledisplaypanel: shown, or back to Layers when it already is; the other two always show it.
        const bool shown = m_panels->currentWidget() == m_displayPanel;
        if (shown && id == u"display.toggledisplaypanel") {
            showPanel(0);
        } else {
            m_panels->setCurrentWidget(m_displayPanel);
            if (m_displayPanelAction) m_displayPanelAction->setChecked(true);
            m_displayPanel->refresh();
        }
        return true;
    }
    return false;
}

void MainWindow::addDisplayPanel(QStackedWidget* stack, QToolBar* strip, QActionGroup* group)
{
    DisplayPanel::Hooks h;
    h.modes = [] {
        QStringList names;
        for (auto m : ViewportWidget::displayModes()) names << ViewportWidget::displayModeName(m);
        return names;
    };
    h.viewport = [this] {
        auto* vp = activeViewport();
        return vp ? vp->title() : QString();
    };
    h.mode = [this] {
        auto* vp = activeViewport();
        return vp ? ViewportWidget::displayModeName(vp->displayMode()) : QString();
    };
    h.setMode = [this](const QString& name, bool all) {
        const auto m = ViewportWidget::displayModeNamed(name);
        if (!m) return;
        if (all) {
            for (auto* vp : m_viewports) vp->setDisplayMode(*m);
        } else if (auto* vp = activeViewport()) {
            vp->setDisplayMode(*m);
        }
    };
    h.flat = [] { return ViewportWidget::flatShade(); };
    h.setFlat = [this](bool on) {
        ViewportWidget::setFlatShade(on);
        for (auto* vp : m_viewports) vp->update();
    };
    h.refreshShade = [this] { runDisplayMoreCommand(QStringLiteral("view.refresh_shade")); };
    m_displayPanel = new DisplayPanel(h, stack);
    stack->addWidget(m_displayPanel);
    const QString art = QStringLiteral("display.toggledisplaypanel");
    QAction* a = strip->addAction(PlaceholderIcon::hasArtwork(art) ? PlaceholderIcon::forCommand(art, QStringLiteral("Display"), true)
                                                                   : PlaceholderIcon::make(QStringLiteral("Display"), false),
                                  QStringLiteral("Display"));
    a->setToolTip(qtr("Display (Toggledisplaypanel): the active view's display mode and shading settings"));
    a->setCheckable(true);
    group->addAction(a);
    m_displayPanelAction = a;
    connect(a, &QAction::triggered, this, [this] {
        m_panels->setCurrentWidget(m_displayPanel);
        m_displayPanel->refresh();
    });
}
