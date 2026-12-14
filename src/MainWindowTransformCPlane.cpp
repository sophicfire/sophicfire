// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19 (docs/commands/solid_split_transform.md): the window's side of Gumball, RemapCPlane, AutoAlignCPlane and
// MPlane: the gumball's switch set from the command, the viewports' construction planes by name, the plane that follows
// a selected planar object, and the plane that follows an object it was attached to.

#include <QMenu>
#include <QSettings>
#include <QToolButton>

#include "MainWindow.h"
#include "ViewportWidget.h"
#include "Language.h"
#include "core/TransformCPlane.h"

void MainWindow::setGumballOn(bool on)
{
    m_gumballOn = on;
    QSettings().setValue(QStringLiteral("gumball/enabled"), on);
    if (m_gumballButton && m_gumballButton->isChecked() != on) m_gumballButton->setChecked(on);  // its toggle does the rest
    updateGumball();
}

void MainWindow::setupTransformCPlane()
{
    m_runner.setTransformCPlaneHooks(
        [this] {
            std::vector<std::string> names;
            for (auto* v : m_viewports) names.push_back(v->title().toStdString());
            return names;
        },
        [this](const std::string& name) -> std::optional<ON_Plane> {
            if (name.empty()) {
                if (ViewportWidget* v = activeViewport()) return v->cplane();
                return std::nullopt;
            }
            for (auto* v : m_viewports)
                if (v->title().compare(QString::fromStdString(name), Qt::CaseInsensitive) == 0) return v->cplane();
            return std::nullopt;
        },
        [this] {
            dn::CommandContext::GumballState s;
            s.on = m_gumballOn;
            s.align = m_gumballAlign == dn::GumballAlign::CPlane ? 1 : m_gumballAlign == dn::GumballAlign::World ? 2 : 0;
            return s;
        },
        [this](const dn::CommandContext::GumballState& s) {
            setGumballOn(s.on);
            setGumballAlign(s.align == 1 ? dn::GumballAlign::CPlane : s.align == 2 ? dn::GumballAlign::World : dn::GumballAlign::Object);
        },
        [this](const std::string& op, std::uint64_t id) { return mplaneAction(op, id); });

    // AutoAlignCPlane's two switches, kept on this Mac; aligning (or putting back) at once when they change.
    {
        QSettings s;
        dn::autoAlignCPlane().enabled = s.value(QStringLiteral("cplane/autoAlign"), false).toBool();
        dn::autoAlignCPlane().sticky = s.value(QStringLiteral("cplane/autoAlignSticky"), false).toBool();
    }
    dn::onAutoAlignCPlaneChanged() = [this] {
        QSettings s;
        s.setValue(QStringLiteral("cplane/autoAlign"), dn::autoAlignCPlane().enabled);
        s.setValue(QStringLiteral("cplane/autoAlignSticky"), dn::autoAlignCPlane().sticky);
        if (m_autoAlignButton && m_autoAlignButton->isChecked() != dn::autoAlignCPlane().enabled)
            m_autoAlignButton->setChecked(dn::autoAlignCPlane().enabled);
        m_autoAlignSelection.clear();  // look at the selection afresh
        transformCPlaneDocChanged();
    };
}

void MainWindow::autoAlignStatusButton(QToolButton* b)
{
    // Left click turns AutoAlignCPlane on or off; the right-click menu has Sticky.
    m_autoAlignButton = b;
    b->setChecked(dn::autoAlignCPlane().enabled);
    b->setToolTip(qtr("Auto CPlane: the construction plane lines up with a selected planar object (right-click: Sticky)"));
    connect(b, &QToolButton::toggled, this, [](bool on) {
        if (dn::autoAlignCPlane().enabled == on) return;
        dn::autoAlignCPlane().enabled = on;
        if (dn::onAutoAlignCPlaneChanged()) dn::onAutoAlignCPlaneChanged()();
    });
    auto* menu = new QMenu(b);
    QAction* sticky = menu->addAction(qtr("Sticky"));
    sticky->setCheckable(true);
    connect(menu, &QMenu::aboutToShow, this, [sticky] { sticky->setChecked(dn::autoAlignCPlane().sticky); });
    connect(sticky, &QAction::toggled, this, [](bool on) {
        if (dn::autoAlignCPlane().sticky == on) return;
        dn::autoAlignCPlane().sticky = on;
        if (dn::onAutoAlignCPlaneChanged()) dn::onAutoAlignCPlaneChanged()();
    });
    b->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(b, &QWidget::customContextMenuRequested, this, [b, menu](const QPoint& at) { menu->popup(b->mapToGlobal(at)); });
}

std::string MainWindow::mplaneAction(const std::string& op, std::uint64_t id)
{
    ViewportWidget* vp = activeViewport();
    if (!vp) return {};
    if (op == "disable") {
        if (!m_mplanes.erase(vp)) return {};
        return "The construction plane no longer follows an object.";
    }
    if (op == "update") {
        auto it = m_mplanes.find(vp);
        if (it == m_mplanes.end()) return {};
        id = it->second.object;
    }
    const dn::Object* o = m_doc.find(id);
    if (!o) return {};
    m_mplanes[vp] = {id, dn::planeInFrame(vp->cplane(), o->frame)};
    return op == "update" ? "The construction plane follows its object from where it is now."
                          : "The construction plane follows the object now (MPlane Disable lets it go).";
}

void MainWindow::transformCPlaneDocChanged()
{
    // MPlane: each viewport's plane put where its object's frame takes it; let go when the object is gone.
    for (auto it = m_mplanes.begin(); it != m_mplanes.end();) {
        ViewportWidget* v = it->first;
        const dn::Object* o = m_viewports.contains(v) ? m_doc.find(it->second.object) : nullptr;
        if (!o) {
            it = m_mplanes.erase(it);
            continue;
        }
        const ON_Plane p = dn::planeFromFrame(it->second.local, o->frame);
        if (p.IsValid() && !dn::samePlane(p, v->cplane(), 1e-9)) {
            v->setCPlane(p, false);
            if (v == activeViewport()) m_runner.setCPlane(v->cplane());
        }
        ++it;
    }

    // AutoAlignCPlane: when the selection changes (no command running), the active viewport's plane goes onto a single
    // selected planar object; once nothing planar is selected it comes back, unless Sticky.
    if (m_runner.active()) return;
    std::vector<std::uint64_t> sel;
    for (auto id : m_doc.selected()) sel.push_back(id);
    if (sel == m_autoAlignSelection) return;
    m_autoAlignSelection = sel;
    const auto& settings = dn::autoAlignCPlane();
    ViewportWidget* vp = activeViewport();
    if (!vp) return;
    const auto plane = settings.enabled ? dn::autoAlignPlane(m_doc, vp->cplane()) : std::nullopt;
    if (plane) {
        if (!m_autoAligned || m_autoAlignViewport != vp) {
            m_autoAlignViewport = vp;
            m_autoAlignBefore = vp->cplane();
        }
        m_autoAligned = true;
        vp->setCPlane(*plane, false);
        m_runner.setCPlane(vp->cplane());
        return;
    }
    if (m_autoAligned && (!settings.sticky || !settings.enabled)) {
        if (m_autoAlignViewport && m_autoAlignBefore.IsValid()) {
            m_autoAlignViewport->setCPlane(m_autoAlignBefore, false);
            if (m_autoAlignViewport == activeViewport()) m_runner.setCPlane(m_autoAlignViewport->cplane());
        }
        m_autoAligned = false;
    }
}
