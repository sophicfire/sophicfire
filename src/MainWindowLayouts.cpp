// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Page layouts in the window (docs/commands/layouts_details.md): the viewport area holds the four model viewports and a
// page view (one at a time, chosen by the tabs under them); a page's details are viewports laid over the page view,
// each drawing the model through its detail. A double click in a detail works in it (pan, zoom, edit the model there);
// a double click on the page outside it goes back to the page. The Layouts panel lists the pages.
#include "MainWindow.h"
#include "Language.h"

#include <cmath>

#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>
#include <QToolBar>
#include <QActionGroup>
#include <QVBoxLayout>
#include <QSplitter>
#include <QDir>
#include <QStandardPaths>

#include "PlaceholderIcon.h"
#include "ViewportWidget.h"
#include "core/Layouts.h"
#include "core/LayoutTemplates.h"
#include "core/Picking.h"

namespace {

double mmPerUnit(ON::LengthUnitSystem u)
{
    const double s = ON::UnitScale(u, ON::LengthUnitSystem::Millimeters);
    return s > 0 ? s : 1.0;
}

ViewportWidget::DisplayMode displayModeNamed(const std::string& name)
{
    using M = ViewportWidget::DisplayMode;
    if (name == "Shaded" || name == "Rendered" || name == "Technical" || name == "Artistic") return M::Shaded;
    if (name == "Ghosted") return M::Ghosted;
    if (name == "XRay") return M::XRay;
    if (name == "Monochrome") return M::Monochrome;
    if (name == "Pen") return M::Pen;
    return M::Wireframe;
}

// Over a page's details: the page's own objects, which lie on top of the details (a title block, notes, a border). The
// page view draws them too; the details would hide them. Clicks go through.
class PageObjectsOverlay : public QWidget {
public:
    PageObjectsOverlay(ViewportWidget* page, const dn::Document& doc) : QWidget(page), m_page(page), m_doc(doc)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setAttribute(Qt::WA_TranslucentBackground);
        setObjectName(QStringLiteral("pageObjects"));
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const ON_UUID page = m_page->layoutPage();
        if (ON_UuidIsNil(page)) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const dn::Projector project = m_page->projector();
        m_doc.setDrawingSpace(dn::Document::Space{page, 0});
        for (const dn::Object& o : m_doc.objects()) {
            if (o.space != page || !o.geometry || dn::isDetail(*o.geometry) || !m_doc.isVisible(o)) continue;
            const ON_Color c = m_doc.isSelected(o.id) ? ON_Color(240, 200, 0) : m_doc.displayColor(o);
            p.setPen(QPen(QColor(c.Red(), c.Green(), c.Blue()), m_doc.isSelected(o.id) ? 2.0 : 1.2));
            for (const auto& run : dn::screenPiecesOf(m_doc, o, project, false)) {  // no pick box round a text
                if (run.size() == 1) {
                    p.drawEllipse(QPointF(run[0].x, run[0].y), 2.0, 2.0);
                    continue;
                }
                QPainterPath path;
                for (size_t i = 0; i < run.size(); ++i)
                    i ? path.lineTo(run[i].x, run[i].y) : path.moveTo(run[i].x, run[i].y);
                p.drawPath(path);
            }
        }
        m_page->paintAnnotations(p);  // the words of texts, leaders and dimensions (over a detail too)
        m_doc.setDrawingSpace(std::nullopt);
    }

private:
    ViewportWidget* m_page;
    const dn::Document& m_doc;
};

}  // namespace

void MainWindow::installLayoutHooks()
{
    // Layout templates (SaveLayoutTemplate, NewLayout Template=): kept next to the settings when a settings folder is given
    // (a test copy), else in DNURBS's folder under Application Support.
    {
        const QString settings = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
        const QString base = !settings.isEmpty() ? settings
                                                 : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Sophicfire");
        dn::setLayoutTemplateFolder(QDir(base).filePath(QStringLiteral("LayoutTemplates")).toStdString());
    }
    if (!m_rows || m_viewports.isEmpty()) return;
    // The model's four viewports and the page view share the area, one at a time.
    QWidget* area = m_rows->parentWidget();
    auto* column = area ? qobject_cast<QVBoxLayout*>(area->layout()) : nullptr;
    if (!column) return;
    m_viewStack = new QStackedWidget(area);
    delete column->replaceWidget(m_rows, m_viewStack);
    column->setStretchFactor(m_viewStack, 1);
    m_viewStack->addWidget(m_rows);
    m_pageView = new ViewportWidget(ViewportWidget::View::Top, QStringLiteral("Page"), m_viewStack);
    m_pageView->setObjectName(QStringLiteral("pageView"));
    m_pageView->setDocument(&m_doc);
    m_pageView->setLayoutRole(1, ON_nil_uuid, 0);
    m_viewStack->addWidget(m_pageView);
    wireLayoutViewport(m_pageView);
    m_viewports << m_pageView;
    m_pageObjects = new PageObjectsOverlay(m_pageView, m_doc);
    // The page moved or zoomed: the details follow it (the one worked in keeps what was done in it).
    connect(m_pageView, &ViewportWidget::viewMoved, this, [this](ViewportWidget*) {
        captureActiveDetail();
        placeDetails();
    });

    // The tabs: Model and each page, under the viewports on the right of DNURBS's own tools (shown once there are pages).
    if (QLayoutItem* last = column->itemAt(column->count() - 1); last && last->widget())
        if (auto* bar = qobject_cast<QHBoxLayout*>(last->widget()->layout())) {
            m_pageTabs = new QTabBar(last->widget());
            m_pageTabs->setObjectName(QStringLiteral("pageTabs"));
            m_pageTabs->setDrawBase(false);
            m_pageTabs->setExpanding(false);
            m_pageTabs->setDocumentMode(true);
            m_pageTabs->setFocusPolicy(Qt::NoFocus);
            m_pageTabs->setToolTip(qtr("The model and the layout pages: double-click a layout's tab to change its paper (LayoutProperties)"));
            bar->addWidget(m_pageTabs);
            connect(m_pageTabs, &QTabBar::currentChanged, this, [this](int i) {
                if (m_syncingLayouts || i < 0) return;
                m_doc.setCurrentPage(i == 0 || i > int(m_doc.pages().size()) ? ON_nil_uuid : m_doc.pages()[size_t(i - 1)].id);
            });
            connect(m_pageTabs, &QTabBar::tabBarDoubleClicked, this, [this](int i) {
                if (i <= 0) return;
                if (m_runner.active()) m_runner.input(dn::Input::escape());
                m_runner.start("LayoutProperties");
            });
        }

    // The detail worked in: its view kept on it a moment after it last moved.
    m_detailCapture = new QTimer(this);
    m_detailCapture->setSingleShot(true);
    m_detailCapture->setInterval(250);
    connect(m_detailCapture, &QTimer::timeout, this, [this] { captureActiveDetail(); });

    // The Layouts panel, after the others in the panel column.
    if (m_panels && m_panelActions)
        if (auto* strip = qobject_cast<QToolBar*>(m_panelActions->parent())) {
            auto* panel = new QWidget(m_panels);
            panel->setObjectName(QStringLiteral("layoutsPanel"));
            auto* v = new QVBoxLayout(panel);
            v->setContentsMargins(6, 6, 6, 6);
            auto* title = new QLabel(qtr("Layouts"), panel);
            QFont f = title->font();
            f.setBold(true);
            title->setFont(f);
            v->addWidget(title);
            m_layoutsList = new QListWidget(panel);
            m_layoutsList->setObjectName(QStringLiteral("layoutsList"));
            v->addWidget(m_layoutsList, 1);
            connect(m_layoutsList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
                const int row = m_layoutsList->row(it);
                if (row >= 0 && row < int(m_doc.pages().size())) m_doc.setCurrentPage(m_doc.pages()[size_t(row)].id);
            });
            auto selectedPage = [this]() -> ON_UUID {
                const int row = m_layoutsList ? m_layoutsList->currentRow() : -1;
                return row >= 0 && row < int(m_doc.pages().size()) ? m_doc.pages()[size_t(row)].id : ON_nil_uuid;
            };
            auto run = [this](const char* command) {
                if (m_runner.active()) m_runner.input(dn::Input::escape());
                m_runner.start(command);
                m_prompt->setFocus();
            };
            auto step = [this](const char* name, const std::function<bool()>& change) {
                if (m_runner.active()) m_runner.input(dn::Input::escape());
                m_doc.beginUndo(name);
                const bool ok = change();
                if (ok) m_doc.endUndo();
                else m_doc.cancelUndo();
            };
            auto* buttons = new QGridLayout;
            // The style's own spacing: on macOS a push button's frame is drawn past its layout box, so a small spacing
            // makes the rows touch.
            auto button = [&](const char* name, const QString& text, const QString& tip, int r, int c, auto&& fn) {
                auto* b = new QPushButton(text, panel);
                b->setToolTip(tip);
                b->setAutoDefault(false);
                b->setObjectName(QStringLiteral("layouts.") + QLatin1String(name));
                connect(b, &QPushButton::clicked, this, fn);
                buttons->addWidget(b, r, c);
            };
            button("New", qtr("New"), qtr("A new page (NewLayout)"), 0, 0, [run] { run("NewLayout"); });
            button("Copy", qtr("Copy"), qtr("Copy the selected page, with its details and objects"), 0, 1, [this, step, selectedPage] {
                const ON_UUID p = selectedPage();
                if (ON_UuidIsNil(p)) return;
                ON_UUID made = ON_nil_uuid;
                step("Duplicate layout", [&] { return ON_UuidIsNotNil(made = dn::duplicatePage(m_doc, p)); });
                if (ON_UuidIsNotNil(made)) m_doc.setCurrentPage(made);
            });
            button("Rename", qtr("Rename"), qtr("Rename the selected page"), 0, 2, [this, step, selectedPage] {
                const dn::Page* p = m_doc.page(selectedPage());
                if (!p) return;
                bool ok = false;
                const QString name = QInputDialog::getText(this, qtr("Rename layout"), qtr("Name:"), QLineEdit::Normal,
                                                           QString::fromStdString(p->name), &ok)
                                         .trimmed();
                if (!ok || name.isEmpty()) return;
                const ON_UUID id = p->id;
                step("Rename layout", [&] {
                    auto list = m_doc.pages();
                    for (const dn::Page& q : list)
                        if (q.id != id && QString::fromStdString(q.name).compare(name, Qt::CaseInsensitive) == 0) {
                            say(qtr("There is a page called “%1” already.", name));
                            return false;
                        }
                    for (dn::Page& q : list)
                        if (q.id == id) q.name = name.toStdString();
                    m_doc.setPages(std::move(list));
                    return true;
                });
            });
            button("Delete", qtr("Delete"), qtr("Delete the selected page and its objects (can be undone)"), 1, 0, [this, step, selectedPage] {
                const ON_UUID p = selectedPage();
                if (ON_UuidIsNil(p)) return;
                step("Delete layout", [&] { return dn::deletePage(m_doc, p); });
            });
            button("Up", qtr("Up"), qtr("Move it one place earlier"), 1, 1, [this, step, selectedPage] {
                const ON_UUID p = selectedPage();
                const int row = m_layoutsList->currentRow();
                if (ON_UuidIsNil(p) || row <= 0) return;
                step("Move layout", [&] { return dn::movePage(m_doc, p, row - 1); });
                m_layoutsList->setCurrentRow(row - 1);
            });
            button("Down", qtr("Down"), qtr("Move it one place later"), 1, 2, [this, step, selectedPage] {
                const ON_UUID p = selectedPage();
                const int row = m_layoutsList->currentRow();
                if (ON_UuidIsNil(p) || row + 1 >= int(m_doc.pages().size())) return;
                step("Move layout", [&] { return dn::movePage(m_doc, p, row + 1); });
                m_layoutsList->setCurrentRow(row + 1);
            });
            button("Paper", qtr("Paper"), qtr("Paper and margins (LayoutProperties), for the selected page"), 2, 0, [this, run, selectedPage] {
                const ON_UUID p = selectedPage();
                if (ON_UuidIsNotNil(p)) m_doc.setCurrentPage(p);
                run("LayoutProperties");
            });
            button("Import", qtr("Import"), qtr("Import a page from another 3dm (ImportLayout)"), 2, 1, [run] { run("ImportLayout"); });
            button("Model", qtr("Model"), qtr("Back to the model views"), 2, 2, [this] { m_doc.setCurrentPage(ON_nil_uuid); });
            // Templates (修正：模版): a new page from one, the selected page saved as one; a row of two under the grid.
            auto* templates = new QHBoxLayout;
            auto addTemplateButton = [&](const char* name, const QString& text, const QString& tip, auto&& fn) {
                auto* b = new QPushButton(text, panel);
                b->setToolTip(tip);
                b->setAutoDefault(false);
                b->setObjectName(QStringLiteral("layouts.") + QLatin1String(name));
                connect(b, &QPushButton::clicked, this, fn);
                templates->addWidget(b);
            };
            addTemplateButton("From Template", qtr("From Template"), qtr("A new page from a template (NewLayout Template=)"), [this] {
                if (m_runner.active()) m_runner.input(dn::Input::escape());
                m_runner.start("NewLayout", "Template");
                m_prompt->setFocus();
            });
            addTemplateButton("Save Template", qtr("Save Template"), qtr("Save the selected page as a template (SaveLayoutTemplate)"), [run, this, selectedPage] {
                const ON_UUID p = selectedPage();
                if (ON_UuidIsNotNil(p)) m_doc.setCurrentPage(p);
                run("SaveLayoutTemplate");
            });
            v->addLayout(buttons);
            v->addLayout(templates);
            m_layoutsPanel = panel;
            const int index = m_panels->addWidget(panel);
            const QString art = QStringLiteral("window.layouts");
            QAction* a = strip->addAction(PlaceholderIcon::hasArtwork(art) ? PlaceholderIcon::forCommand(art, QStringLiteral("Layouts"), true)
                                                                           : PlaceholderIcon::make(QStringLiteral("Layouts"), false),
                                          QStringLiteral("Layouts"));
            a->setToolTip(qtr("Layouts: every page listed; new, copy, rename, delete, reorder, change the paper"));
            a->setCheckable(true);
            m_panelActions->addAction(a);
            connect(a, &QAction::triggered, this, [this, index] {
                m_panels->setCurrentIndex(index);
                refreshLayoutsPanel();
            });
        }
    syncLayouts();
}

bool MainWindow::runLayoutsCommand(const QString& name)
{
    if (name.trimmed().compare(QStringLiteral("Layouts"), Qt::CaseInsensitive) != 0 || !m_layoutsPanel || !m_panels) return false;
    if (m_panels->currentWidget() == m_layoutsPanel) {
        showPanel(0);
        return true;
    }
    m_panels->setCurrentWidget(m_layoutsPanel);
    if (m_panelActions)
        for (QAction* a : m_panelActions->actions())
            if (a->text() == u"Layouts") a->setChecked(true);
    refreshLayoutsPanel();
    return true;
}

void MainWindow::refreshLayoutsPanel()
{
    if (!m_layoutsList) return;
    const QSignalBlocker block(m_layoutsList);
    const int keep = m_layoutsList->currentRow();
    m_layoutsList->clear();
    int current = -1;
    for (size_t i = 0; i < m_doc.pages().size(); ++i) {
        const dn::Page& p = m_doc.pages()[i];
        const QString size = QString::fromStdString(dn::paperSizeName(p.width, p.height));
        auto* it = new QListWidgetItem(QStringLiteral("%1    %2 %3×%4")
                                           .arg(QString::fromStdString(p.name), size)
                                           .arg(p.width, 0, 'g', 6)
                                           .arg(p.height, 0, 'g', 6));
        if (p.id == m_doc.currentPage()) {
            QFont f = it->font();
            f.setBold(true);
            it->setFont(f);
            current = int(i);
        }
        m_layoutsList->addItem(it);
    }
    m_layoutsList->setCurrentRow(keep >= 0 && keep < m_layoutsList->count() ? keep : current);
}

void MainWindow::wireLayoutViewport(ViewportWidget* vp)
{
    ViewportWidget* model = m_viewports.front();  // its signals carry the window's handling; these send theirs there
    vp->installEventFilter(this);
    connectCameraSignals(vp);
    connect(vp, &ViewportWidget::cursorMoved, model, &ViewportWidget::cursorMoved);
    connect(vp, &ViewportWidget::enterPressed, model, &ViewportWidget::enterPressed);
    connect(vp, &ViewportWidget::strokeDragged, model, &ViewportWidget::strokeDragged);
    connect(vp, &ViewportWidget::strokeMoved, model, &ViewportWidget::strokeMoved);
    connect(vp, &ViewportWidget::pointDragged, this, &MainWindow::dragPoints);
    connect(vp, &ViewportWidget::gumballDragged, this, &MainWindow::dragGumball);
    connect(vp, &ViewportWidget::gumballClicked, this, &MainWindow::typeGumball);
    connect(vp, &ViewportWidget::dragToolDone, this, [this](ViewportWidget*) {
        for (auto* v : m_viewports) v->setDragTool(ViewportWidget::DragTool::None);
        if (m_runner.runningName() == "Zoom") m_runner.input(dn::Input::typed("DragDone"));  // Zoom's window dragged: it ends
    });
    vp->setPointDragTest([this](ViewportWidget* v, const QPointF& at) {
        if (m_runner.active() || !m_doc.anyPointsOn() || m_subdBoxMode) return false;
        return bool(dn::pickControlPoint(m_doc, v->projector(), ON_2dPoint(at.x(), at.y()), 6.0));
    });
    if (vp == m_pageView) {
        // The page: while a detail is worked in, a click or box there does nothing (it is the model being worked);
        // a double click goes back to the page. Otherwise a double click in a detail works in it.
        connect(vp, &ViewportWidget::activated, this, [this](ViewportWidget* v) {
            if (!m_doc.activeDetail()) activateViewport(v);
        });
        connect(vp, &ViewportWidget::clicked, this, [this, model](ViewportWidget* v, const QPointF& s, const ON_3dPoint& p, Qt::KeyboardModifiers m) {
            if (!m_doc.activeDetail()) emit model->clicked(v, s, p, m);
        });
        connect(vp, &ViewportWidget::boxDragged, this, [this, model](ViewportWidget* v, const QRectF& r, bool crossing, Qt::KeyboardModifiers m) {
            if (!m_doc.activeDetail()) emit model->boxDragged(v, r, crossing, m);
        });
        connect(vp, &ViewportWidget::doubleClicked, this, [this, model](ViewportWidget* v, const QPointF& screen) {
            if (m_doc.activeDetail()) {
                captureActiveDetail();
                m_doc.setActiveDetail(0);
                say(qtr("Back to the layout page."));
                return;
            }
            if (!m_runner.active())
                for (const DetailViewport& d : m_detailViews)
                    if (d.vp->geometry().contains(screen.toPoint())) {
                        m_doc.setActiveDetail(d.id);
                        say(qtr("In the detail: pan, zoom and change the model; double-click outside the detail to go back to the page."));
                        return;
                    }
            emit model->doubleClicked(v, screen);
        });
    } else {
        connect(vp, &ViewportWidget::activated, this, &MainWindow::activateViewport);
        connect(vp, &ViewportWidget::clicked, model, &ViewportWidget::clicked);
        connect(vp, &ViewportWidget::boxDragged, model, &ViewportWidget::boxDragged);
        connect(vp, &ViewportWidget::doubleClicked, model, &ViewportWidget::doubleClicked);
        connect(vp, &ViewportWidget::viewMoved, this, [this](ViewportWidget* v) {
            if (m_detailCapture && v->layoutDetail() == m_doc.activeDetail()) m_detailCapture->start();
        });
    }
}

void MainWindow::applyDetailView(ViewportWidget* vp, const ON_DetailView& d)
{
    vp->setLocked(false);
    vp->applyNamedView(d.m_view, false);
    vp->setDisplayMode(displayModeNamed(dn::detailDisplayMode(d)));
}

void MainWindow::placeDetails()
{
    if (m_pageObjects && m_pageView) {  // the page's objects over the details, as the page is framed now
        m_pageObjects->setGeometry(m_pageView->rect());
        m_pageObjects->raise();
        m_pageObjects->update();
    }
    if (!m_pageView || m_detailViews.empty()) return;
    const double k = m_pageView->pixelsPerUnit();  // page pixels per mm
    m_placedPagePx = k;
    const double per = mmPerUnit(m_doc.units());
    for (DetailViewport& dv : m_detailViews) {
        const dn::Object* o = m_doc.find(dv.id);
        const ON_DetailView* d = o ? dn::asDetail(o->geometry.get()) : nullptr;
        if (!d) continue;
        const ON_BoundingBox r = dn::detailRect(*d);
        const QPointF a = m_pageView->worldToScreen(ON_3dPoint(r.m_min.x, r.m_max.y, 0)),
                      b = m_pageView->worldToScreen(ON_3dPoint(r.m_max.x, r.m_min.y, 0));
        const QRect g = QRectF(a, b).normalized().toAlignedRect();
        if (dv.vp->geometry() != g) dv.vp->setGeometry(g);
        if (dv.applied != o->geometry.get()) {
            applyDetailView(dv.vp, *d);
            dv.applied = o->geometry.get();
        }
        if (dn::detailParallel(*d) && d->m_page_per_model_ratio > 0 && k > 0) {
            dv.vp->setLocked(false);
            dv.vp->setParallelFrame(k * d->m_page_per_model_ratio * per, dn::detailCentre(*d));
        }
        dv.vp->setLocked(dn::detailLocked(*d));
    }
}

void MainWindow::captureActiveDetail()
{
    const dn::ObjectId id = m_doc.activeDetail();
    if (!id || !(m_placedPagePx > 0)) return;
    auto it = std::find_if(m_detailViews.begin(), m_detailViews.end(), [id](const DetailViewport& d) { return d.id == id; });
    const dn::Object* o = m_doc.find(id);
    const ON_DetailView* d = o ? dn::asDetail(o->geometry.get()) : nullptr;
    if (it == m_detailViews.end() || !d || dn::detailLocked(*d) || it->applied != o->geometry.get()) return;
    const ON_3dmView v = it->vp->namedView();
    double scale = 0;
    if (v.m_vp.IsParallelProjection()) {
        const double px = it->vp->pixelsPerUnit();
        if (!(px > 0)) return;
        scale = mmPerUnit(m_doc.units()) * m_placedPagePx / px;  // model mm per paper mm
    }
    const ON_DetailView changed = dn::detailWithCamera(*d, v, scale, m_doc.units());
    // Nothing to keep when it has not moved.
    const bool sameScale = std::abs(dn::detailScale(changed) - dn::detailScale(*d)) <= 1e-9 * std::max(1.0, dn::detailScale(*d));
    const double tol = 1e-6 * std::max(1.0, dn::detailScale(*d));
    if (sameScale && dn::detailCentre(changed).DistanceTo(dn::detailCentre(*d)) <= tol &&
        (changed.m_view.m_vp.CameraDirection() - d->m_view.m_vp.CameraDirection()).Length() < 1e-9 &&
        (changed.m_view.m_vp.CameraUp() - d->m_view.m_vp.CameraUp()).Length() < 1e-9)
        return;
    m_doc.replace(id, changed);
    // Kept as drawn: no need to put the view on it again.
    if (const dn::Object* now = m_doc.find(id)) it->applied = now->geometry.get();
}

void MainWindow::syncLayouts()
{
    if (m_syncingLayouts || !m_viewStack || !m_pageView) return;
    const QScopedValueRollback<bool> guard(m_syncingLayouts, true);
    const ON_UUID current = m_doc.currentPage();

    // Tabs: Model and the pages, shown once there is a page.
    if (m_pageTabs) {
        const QSignalBlocker block(m_pageTabs);
        QStringList want{QStringLiteral("Model")};
        for (const dn::Page& p : m_doc.pages()) want << QString::fromStdString(p.name);
        QStringList have;
        for (int i = 0; i < m_pageTabs->count(); ++i) have << m_pageTabs->tabText(i);
        if (want != have) {
            while (m_pageTabs->count()) m_pageTabs->removeTab(0);
            for (const QString& t : want) m_pageTabs->addTab(t);
        }
        int index = 0;
        for (size_t i = 0; i < m_doc.pages().size(); ++i)
            if (m_doc.pages()[i].id == current) index = int(i) + 1;
        m_pageTabs->setCurrentIndex(index);
        m_pageTabs->setVisible(!m_doc.pages().empty());
    }
    if (m_layoutsPanel && m_panels && m_panels->currentWidget() == m_layoutsPanel) refreshLayoutsPanel();

    auto dropDetails = [this](const std::function<bool(const DetailViewport&)>& which) {
        for (auto it = m_detailViews.begin(); it != m_detailViews.end();) {
            if (!which(*it)) {
                ++it;
                continue;
            }
            ViewportWidget* gone = it->vp;
            m_viewports.removeAll(gone);
            if (gone->property("active").toBool()) activateViewport(m_pageView);
            gone->hide();
            gone->deleteLater();
            it = m_detailViews.erase(it);
        }
    };

    if (ON_UuidIsNil(current)) {
        if (m_viewStack->currentIndex() != 0) {
            dropDetails([](const DetailViewport&) { return true; });
            m_viewStack->setCurrentIndex(0);
            ViewportWidget* back = m_viewports.contains(m_modelActive) ? m_modelActive : m_viewports.value(1);
            activateViewport(back);
        }
        m_shownPage = ON_nil_uuid;
        return;
    }
    const dn::Page* page = m_doc.page(current);
    if (m_shownPage != current) {
        dropDetails([](const DetailViewport&) { return true; });
        if (m_viewStack->currentIndex() == 0) {
            ViewportWidget* a = activeViewport();
            if (a && a->layoutRole() == 0) m_modelActive = a;
        }
        m_viewStack->setCurrentIndex(1);
        m_pageView->setLayoutRole(1, current, 0, page->width, page->height);
        // The whole sheet in view, a little room round it.
        const double mx = 0.04 * page->width, my = 0.04 * page->height;
        m_pageView->zoomTo(ON_BoundingBox(ON_3dPoint(-mx, -my, 0), ON_3dPoint(page->width + mx, page->height + my, 0)));
        m_shownPage = current;
        activateViewport(m_pageView);
    } else {
        m_pageView->setLayoutRole(1, current, 0, page->width, page->height);  // LayoutProperties may have changed it
    }

    // The page's details as viewports over it (shown ones only).
    std::vector<dn::ObjectId> ids;
    for (dn::ObjectId id : dn::pageDetails(m_doc, current))
        if (const dn::Object* o = m_doc.find(id); o && !o->hidden && m_doc.layerShown(o->layer)) ids.push_back(id);
    dropDetails([&ids](const DetailViewport& d) { return std::find(ids.begin(), ids.end(), d.id) == ids.end(); });
    for (dn::ObjectId id : ids) {
        if (std::any_of(m_detailViews.begin(), m_detailViews.end(), [id](const DetailViewport& d) { return d.id == id; })) continue;
        auto* vp = new ViewportWidget(ViewportWidget::View::Top, QStringLiteral("Detail"), m_pageView);
        vp->setObjectName(QStringLiteral("detailView"));
        vp->setDocument(&m_doc);
        vp->setLayoutRole(2, current, id);
        wireLayoutViewport(vp);
        m_viewports << vp;
        m_detailViews.push_back({vp, id, nullptr});
        vp->show();
    }
    placeDetails();

    // The one worked in takes the mouse and is the active viewport; the others let clicks through to the page.
    const dn::ObjectId working = m_doc.activeDetail();
    for (DetailViewport& d : m_detailViews) {
        d.vp->setAttribute(Qt::WA_TransparentForMouseEvents, d.id != working);
        d.vp->update();
        if (d.id == working && activeViewport() != d.vp) activateViewport(d.vp);
    }
    if (!working) {
        ViewportWidget* a = activeViewport();
        if (!a || a->layoutRole() == 2 || a->layoutRole() == 0) activateViewport(m_pageView);
    }
    m_pageView->update();
}
