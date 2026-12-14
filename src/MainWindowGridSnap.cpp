// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 17, grid_snap card (docs/commands/grid_snap.md): what the window does for the grid and the snapping switches.
// Grid Snap (status bar, F9, Snap) moves the cursor's point to the active viewport's grid; Ortho (F8) keeps it to
// OrthoAngle's directions; both are this Mac's settings. Each viewport has its own grid (GridOptions), kept in the 3dm
// with its view. The arrow keys turn a Perspective view by SetRotateIncrement's degrees. Viewport Properties is a small
// window for the active viewport (its title menu, ViewportProperties).
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>
#include <functional>

#include "Language.h"
#include "MainWindow.h"
#include "ViewportWidget.h"
#include "core/GridSnap.h"

// The Viewport Properties window: the active viewport's title, size, projection, lens, camera and target, and grid. A
// change takes effect at once; the fields follow the viewport (a timer reads it again, leaving the field being typed in).
class ViewportPropertiesWindow : public QDialog {
public:
    ViewportPropertiesWindow(MainWindow* owner, std::function<ViewportWidget*()> active,
                             std::function<bool(const QString&, double)> viewAction)
        : QDialog(owner), m_active(std::move(active)), m_viewAction(std::move(viewAction))
    {
        setObjectName(QStringLiteral("viewportPropertiesWindow"));
        setWindowTitle(qtr("Viewport Properties"));
        setWindowFlag(Qt::Tool, true);
        setModal(false);
        setAttribute(Qt::WA_DeleteOnClose, false);
        // Shown beside the work without taking the keys: typing goes on to the command line (a key typed into the
        // Projection choice would pick a projection by its first letter).
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        auto* v = new QVBoxLayout(this);

        auto* view = new QGroupBox(qtr("Viewport"));
        auto* vf = new QFormLayout(view);
        m_title = new QLabel;
        m_title->setObjectName(QStringLiteral("vpTitle"));
        vf->addRow(qtr("Title"), m_title);
        m_size = new QLabel;
        m_size->setObjectName(QStringLiteral("vpSize"));
        vf->addRow(qtr("Size"), m_size);
        m_projection = new QComboBox;
        m_projection->setObjectName(QStringLiteral("vpProjection"));
        m_projection->addItem(qtr("Parallel"));
        m_projection->addItem(qtr("Perspective"));
        m_projection->setFocusPolicy(Qt::ClickFocus);
        vf->addRow(qtr("Projection"), m_projection);
        m_lens = number(QStringLiteral("vpLens"), 1, 10000, 1);
        vf->addRow(qtr("Lens length (mm)"), m_lens);
        v->addWidget(view);

        auto* cam = new QGroupBox(qtr("Camera"));
        auto* cf = new QFormLayout(cam);
        for (int i = 0; i < 3; ++i) m_eye[i] = number(QStringLiteral("vpCamera%1").arg(QChar(u'X' + i)), -1e7, 1e7, 3);
        for (int i = 0; i < 3; ++i) m_target[i] = number(QStringLiteral("vpTarget%1").arg(QChar(u'X' + i)), -1e7, 1e7, 3);
        cf->addRow(qtr("Location"), row(m_eye));
        cf->addRow(qtr("Target"), row(m_target));
        v->addWidget(cam);

        auto* grid = new QGroupBox(qtr("Grid"));
        auto* gf = new QFormLayout(grid);
        m_showGrid = new QCheckBox(qtr("Show grid lines"));
        m_showGrid->setObjectName(QStringLiteral("vpShowGrid"));
        m_showAxes = new QCheckBox(qtr("Show grid axes"));
        m_showAxes->setObjectName(QStringLiteral("vpShowAxes"));
        gf->addRow(m_showGrid);
        gf->addRow(m_showAxes);
        m_spacing = number(QStringLiteral("vpSpacing"), 1e-6, 1e6, 4);
        gf->addRow(qtr("Grid line spacing"), m_spacing);
        m_major = new QSpinBox;
        m_major->setObjectName(QStringLiteral("vpMajorEvery"));
        m_major->setRange(1, 1000);
        gf->addRow(qtr("Thick line every"), m_major);
        m_extents = number(QStringLiteral("vpExtents"), 1e-6, 1e8, 4);
        gf->addRow(qtr("Extents"), m_extents);
        m_snap = number(QStringLiteral("vpSnapSpacing"), 1e-6, 1e6, 4);
        gf->addRow(qtr("Snap spacing"), m_snap);
        v->addWidget(grid);

        connect(m_projection, &QComboBox::activated, this, [this](int i) {
            ViewportWidget* vp = m_active();
            if (!vp || (i == 1) == (vp->view() == ViewportWidget::View::Perspective)) return;
            m_viewAction(QStringLiteral("viewportproperties:toggleprojection"), 0);
            refresh(true);
        });
        connect(m_lens, &QDoubleSpinBox::editingFinished, this, [this] {
            ViewportWidget* vp = m_active();
            if (vp && (vp->view() == ViewportWidget::View::Perspective) && std::abs(vp->lensLength() - m_lens->value()) > 1e-9)
                m_viewAction(QStringLiteral("lens"), m_lens->value());
        });
        auto placeCamera = [this] {
            ViewportWidget* vp = m_active();
            if (!vp) return;
            const ON_3dPoint eye(m_eye[0]->value(), m_eye[1]->value(), m_eye[2]->value());
            const ON_3dPoint target(m_target[0]->value(), m_target[1]->value(), m_target[2]->value());
            if (eye.DistanceTo(vp->cameraLocation()) < 1e-6 && target.DistanceTo(vp->targetPoint()) < 1e-6) return;
            m_viewAction(QStringLiteral("placecamera:%1,%2,%3,%4,%5,%6")
                             .arg(eye.x, 0, 'g', 17).arg(eye.y, 0, 'g', 17).arg(eye.z, 0, 'g', 17)
                             .arg(target.x, 0, 'g', 17).arg(target.y, 0, 'g', 17).arg(target.z, 0, 'g', 17),
                         0);
        };
        for (auto* s : m_eye) connect(s, &QDoubleSpinBox::editingFinished, this, placeCamera);
        for (auto* s : m_target) connect(s, &QDoubleSpinBox::editingFinished, this, placeCamera);
        auto gridChanged = [this] {
            ViewportWidget* vp = m_active();
            if (!vp || m_filling) return;
            dn::GridSettings g = vp->grid();
            g.showGrid = m_showGrid->isChecked();
            g.showAxes = m_showAxes->isChecked();
            g.spacing = m_spacing->value();
            g.majorEvery = m_major->value();
            g.extents = m_extents->value();
            g.snapSpacing = m_snap->value();
            vp->setGrid(g);
        };
        connect(m_showGrid, &QCheckBox::toggled, this, gridChanged);
        connect(m_showAxes, &QCheckBox::toggled, this, gridChanged);
        for (auto* s : {m_spacing, m_extents, m_snap}) connect(s, &QDoubleSpinBox::editingFinished, this, gridChanged);
        connect(m_major, &QSpinBox::editingFinished, this, gridChanged);

        m_timer.setInterval(200);
        connect(&m_timer, &QTimer::timeout, this, [this] { refresh(false); });
    }

    void showFor()
    {
        refresh(true);
        show();
        raise();
        m_timer.start();
    }

    // The fields from the active viewport; `all`: the one being typed in too.
    void refresh(bool all)
    {
        ViewportWidget* vp = m_active();
        if (!vp) return;
        m_filling = true;
        auto set = [all](QDoubleSpinBox* s, double v) {
            if ((all || !s->hasFocus()) && std::abs(s->value() - v) > 1e-9) {
                const QSignalBlocker block(s);
                s->setValue(v);
            }
        };
        m_title->setText(qtr(vp->title()));
        m_size->setText(QStringLiteral("%1 x %2").arg(vp->width()).arg(vp->height()));
        {
            const QSignalBlocker block(m_projection);
            m_projection->setCurrentIndex((vp->view() == ViewportWidget::View::Perspective) ? 1 : 0);
        }
        m_lens->setEnabled((vp->view() == ViewportWidget::View::Perspective));
        set(m_lens, vp->lensLength());
        const ON_3dPoint eye = vp->cameraLocation(), target = vp->targetPoint();
        for (int i = 0; i < 3; ++i) set(m_eye[i], eye[i]), set(m_target[i], target[i]);
        const dn::GridSettings& g = vp->grid();
        {
            const QSignalBlocker b1(m_showGrid), b2(m_showAxes);
            m_showGrid->setChecked(g.showGrid);
            m_showAxes->setChecked(g.showAxes);
        }
        set(m_spacing, g.spacing);
        if (all || !m_major->hasFocus()) {
            const QSignalBlocker block(m_major);
            m_major->setValue(g.majorEvery);
        }
        set(m_extents, g.extents);
        set(m_snap, g.snapSpacing);
        m_filling = false;
    }

protected:
    void hideEvent(QHideEvent* e) override
    {
        m_timer.stop();
        QDialog::hideEvent(e);
    }

private:
    static QDoubleSpinBox* number(const QString& name, double lo, double hi, int decimals)
    {
        auto* s = new QDoubleSpinBox;
        s->setObjectName(name);
        s->setRange(lo, hi);
        s->setDecimals(decimals);
        s->setKeyboardTracking(false);
        s->setButtonSymbols(QAbstractSpinBox::NoButtons);
        return s;
    }
    static QWidget* row(QDoubleSpinBox* const (&s)[3])
    {
        auto* w = new QWidget;
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        for (auto* x : s) h->addWidget(x);
        return w;
    }

    std::function<ViewportWidget*()> m_active;
    std::function<bool(const QString&, double)> m_viewAction;
    QLabel* m_title = nullptr;
    QLabel* m_size = nullptr;
    QComboBox* m_projection = nullptr;
    QDoubleSpinBox* m_lens = nullptr;
    QDoubleSpinBox* m_eye[3] = {};
    QDoubleSpinBox* m_target[3] = {};
    QCheckBox* m_showGrid = nullptr;
    QCheckBox* m_showAxes = nullptr;
    QDoubleSpinBox* m_spacing = nullptr;
    QSpinBox* m_major = nullptr;
    QDoubleSpinBox* m_extents = nullptr;
    QDoubleSpinBox* m_snap = nullptr;
    QTimer m_timer;
    bool m_filling = false;
};

void MainWindow::setupGridSnap()
{
    QSettings s;
    m_gridSnap = s.value(QStringLiteral("gridsnap/enabled"), false).toBool();
    m_orthoAngle = s.value(QStringLiteral("ortho/angle"), 90.0).toDouble();
    if (!(m_orthoAngle > 0 && m_orthoAngle <= 180)) m_orthoAngle = 90;
    m_rotateIncrement = s.value(QStringLiteral("view/rotateIncrement"), 15.0).toDouble();
    if (!(m_rotateIncrement > 0 && m_rotateIncrement <= 180)) m_rotateIncrement = 15;
    m_pageSnap = s.value(QStringLiteral("gridsnap/pageSpacing"), 1.0).toDouble();
    if (!(m_pageSnap > 0)) m_pageSnap = 1;
    if (m_gridSnapButton) gridSnapStatusButton(m_gridSnapButton, false);
    if (m_orthoButton) gridSnapStatusButton(m_orthoButton, true);
    // F8 Ortho, F9 Grid Snap (card decision 4; with Fn on a Mac keyboard).
    auto* f8 = new QShortcut(QKeySequence(Qt::Key_F8), this);
    f8->setContext(Qt::WindowShortcut);
    connect(f8, &QShortcut::activated, this, [this] {
        setOrtho(!m_ortho);
        say(m_ortho ? qtr("Ortho on.") : qtr("Ortho off."));
    });
    auto* f9 = new QShortcut(QKeySequence(Qt::Key_F9), this);
    f9->setContext(Qt::WindowShortcut);
    connect(f9, &QShortcut::activated, this, [this] {
        setGridSnap(!m_gridSnap);
        say(m_gridSnap ? qtr("Grid Snap on.") : qtr("Grid Snap off."));
    });
    m_runner.setGridSnapHooks([this] { return std::optional<dn::GridSnapState>(gridSnapState()); },
                              [this](const dn::GridSnapState& st, bool all) { setGridSnapState(st, all); });
    for (auto* vp : m_viewports)
        connect(vp, &ViewportWidget::propertiesAsked, this, [this](ViewportWidget* v) {
            activateViewport(v);
            showViewportProperties(v);
        });
}

void MainWindow::gridSnapStatusButton(QToolButton* b, bool ortho)
{
    if (ortho) {
        m_orthoButton = b;
        b->setToolTip(qtr("Ortho (F8): points go along the construction plane at steps of %1 degrees from the last point "
                          "(OrthoAngle); hold Shift to switch it for a moment",
                          QString::number(m_orthoAngle)));
        return;
    }
    const bool first = m_gridSnapButton != b;
    m_gridSnapButton = b;
    if (first) m_gridSnap = QSettings().value(QStringLiteral("gridsnap/enabled"), false).toBool();
    b->setObjectName(QStringLiteral("gridSnapButton"));
    {
        const QSignalBlocker block(b);
        b->setChecked(m_gridSnap);
    }
    b->setToolTip(qtr("Grid Snap (F9): the cursor goes to the nearest grid point, in steps of the viewport's snap spacing "
                      "(SnapSize); object snaps come first"));
    if (first) connect(b, &QToolButton::toggled, this, [this](bool on) { setGridSnap(on); });
}

dn::GridSnapState MainWindow::gridSnapState() const
{
    dn::GridSnapState s;
    if (const ViewportWidget* vp = activeViewport()) {
        s.grid = vp->grid();
        s.page = vp->layoutRole() == 1;
    }
    s.gridSnap = m_gridSnap;
    s.ortho = m_ortho;
    s.orthoAngle = m_orthoAngle;
    s.rotateIncrement = m_rotateIncrement;
    s.pageSnap = m_pageSnap;
    return s;
}

void MainWindow::setGridSnapState(const dn::GridSnapState& s, bool allViewports)
{
    if (ViewportWidget* vp = activeViewport(); vp && vp->layoutRole() != 1) vp->setGrid(s.grid);
    if (allViewports)
        for (auto* v : m_viewports)
            if (v->layoutRole() == 0) v->setGrid(s.grid);
    if (s.gridSnap != m_gridSnap) setGridSnap(s.gridSnap);
    if (s.ortho != m_ortho) setOrtho(s.ortho);
    QSettings q;
    if (s.orthoAngle != m_orthoAngle) {
        m_orthoAngle = s.orthoAngle;
        q.setValue(QStringLiteral("ortho/angle"), m_orthoAngle);
        if (m_orthoButton) gridSnapStatusButton(m_orthoButton, true);  // its tip names the angle
    }
    if (s.rotateIncrement != m_rotateIncrement) {
        m_rotateIncrement = s.rotateIncrement;
        q.setValue(QStringLiteral("view/rotateIncrement"), m_rotateIncrement);
    }
    if (s.pageSnap != m_pageSnap) {
        m_pageSnap = s.pageSnap;
        q.setValue(QStringLiteral("gridsnap/pageSpacing"), m_pageSnap);
    }
    if (m_viewportProps && m_viewportProps->isVisible()) m_viewportProps->refresh(false);
    replayHover();
}

void MainWindow::setGridSnap(bool on)
{
    if (m_gridSnapButton && m_gridSnapButton->isChecked() != on) {
        const QSignalBlocker block(m_gridSnapButton);
        m_gridSnapButton->setChecked(on);
    }
    if (m_gridSnap == on) return;
    m_gridSnap = on;
    QSettings().setValue(QStringLiteral("gridsnap/enabled"), on);
    replayHover();
}

void MainWindow::setOrtho(bool on)
{
    // Through the status bar's button, which saves it (MainWindow::buildStatusBar).
    if (m_orthoButton) m_orthoButton->setChecked(on);
    if (m_ortho != on) {
        m_ortho = on;
        QSettings().setValue(QStringLiteral("ortho/enabled"), on);
    }
    replayHover();
}

double MainWindow::gridSnapStep(const ViewportWidget* vp) const
{
    if (!m_gridSnap || !vp) return 0;
    if (vp->layoutRole() == 1) return m_pageSnap;  // a page: its own step, in its units (card section 2)
    return dn::saneGrid(vp->grid()).snapSpacing;
}

ON_3dPoint MainWindow::gridSnapped(ViewportWidget* vp, const ON_3dPoint& p, const std::optional<ON_3dPoint>& base, bool square) const
{
    const double step = gridSnapStep(vp);
    if (!(step > 0) || !p.IsValid()) return p;
    if (base && square) return dn::steppedFrom(*base, p, vp->cplane(), step);
    // With Ortho the direction is kept and the distance stepped (card section 2).
    if (base) return dn::steppedAlong(*base, p, step);
    return dn::gridPoint(p, vp->cplane(), step);
}

bool MainWindow::gridSnapEvent(QObject* watched, QEvent* event)
{
    if (event->type() != QEvent::KeyPress) return false;
    auto* ke = static_cast<QKeyEvent*>(event);
    const int k = ke->key();
    if (k != Qt::Key_Left && k != Qt::Key_Right && k != Qt::Key_Up && k != Qt::Key_Down) return false;
    const Qt::KeyboardModifiers mods = ke->modifiers() & ~(Qt::KeypadModifier | Qt::ShiftModifier);
    if (mods != Qt::NoModifier) return false;  // Option+arrows nudge (NudgeUVN), Cmd+arrows are the text's
    // From a viewport, or the command line while it is empty (the keys typed go there).
    const bool fromViewport = qobject_cast<ViewportWidget*>(watched) != nullptr;
    if (!fromViewport && !(watched == m_prompt && m_prompt->text().isEmpty())) return false;
    if (m_runner.active() && m_runner.prompt().sketchInfer) return false;  // Sketch drawing's axis locks
    ViewportWidget* vp = activeViewport();
    if (!vp || !(vp->view() == ViewportWidget::View::Perspective) || vp->locked()) return false;
    // SetRotateIncrement's degrees a press (a third with Shift), like RotateCamera.
    const double step = (ke->modifiers() & Qt::ShiftModifier) ? m_rotateIncrement / 3 : m_rotateIncrement;
    vp->rotateCamera(k == Qt::Key_Left ? -step : k == Qt::Key_Right ? step : 0, k == Qt::Key_Up ? step : k == Qt::Key_Down ? -step : 0);
    vp->commitView();
    return true;
}

std::optional<bool> MainWindow::gridViewAction(const QString& op)
{
    if (!op.startsWith(u"viewportproperties")) return std::nullopt;
    ViewportWidget* vp = activeViewport();
    if (!vp) return false;
    const QString what = op.section(u':', 1);
    if (what.isEmpty()) {
        showViewportProperties(vp);
        return true;
    }
    if (what == u"toggleprojection") {
        if (vp->locked()) {
            say(qtr("%1 is locked: unlock it from its title menu, or with LockViewport.", vp->title()));
            return false;
        }
        const bool ok = vp->toggleSketchProjection();
        m_runner.setCPlane(vp->cplane());
        return ok;
    }
    // The Viewport Properties toolbar's camera buttons: the camera commands, once this one has finished.
    const char* command = what == u"target" ? "PlaceTarget" : what == u"cameraandtarget" ? "PlaceCameraAndTarget"
                          : what == u"lens"  ? "LensLength"
                                             : nullptr;
    if (!command) return false;
    QTimer::singleShot(0, this, [this, command] { m_runner.start(command); });
    return true;
}

void MainWindow::showViewportProperties(ViewportWidget*)
{
    if (!m_viewportProps)
        m_viewportProps = new ViewportPropertiesWindow(
            this, [this] { return activeViewport(); }, [this](const QString& op, double v) { return viewAction(op, v); });
    m_viewportProps->showFor();
}
