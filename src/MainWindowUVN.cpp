// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MoveUVN's small floating window and NudgeUVN's keys (docs/commands/transform_uvn_more.md).
// The window lives as long as the MoveUVN command: three sliders (U, V, N) with number boxes and a step. Dragging a
// slider shows the move in the viewports; letting go applies it (one undo step) and the sliders go back to 0. Closing
// the window ends the command. Option+arrow keys and Option+PageUp / PageDown run NudgeUVN on the selected control points.
#include "MainWindow.h"
#include "Language.h"

#include <array>

#include <QDialog>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QShortcut>
#include <QSlider>

#include "ViewportWidget.h"
#include "core/commands/AxisNudgeCommands.h"
#include "core/commands/TransformMoreCommands.h"

namespace {
constexpr int kTicks = 100;  // a slider's ticks each side; the full swing is ten steps
}

void MainWindow::installUVNHooks()
{
    dn::onMoveUVNWindow() = [this](bool open) {
        if (open) showUVNWindow();
        else if (m_uvnWindow) {
            m_uvnClosing = true;
            m_uvnWindow->hide();
            m_uvnClosing = false;
        }
    };
    // NudgeUVN's keys: Option (Alt) + the arrows along U and V, + PageUp / PageDown along N.
    const std::pair<const char*, const char*> keys[] = {{"Alt+Right", "U+"}, {"Alt+Left", "U-"},       {"Alt+Up", "V+"},
                                                        {"Alt+Down", "V-"},  {"Alt+PgUp", "N+"}, {"Alt+PgDown", "N-"}};
    for (const auto& [key, dir] : keys) {
        auto* sc = new QShortcut(QKeySequence(QString::fromLatin1(key)), this);
        sc->setContext(Qt::WindowShortcut);
        sc->setObjectName(QStringLiteral("nudgeUVN_") + QString::fromLatin1(dir));
        const std::string args = dir;
        connect(sc, &QShortcut::activated, this, [this, args] {
            if (m_runner.active() || !m_doc.hasSelectedPoints()) return;
            m_runner.start("NudgeUVN", args);
        });
    }
}

void MainWindow::refreshUVNPreview()
{
    const dn::Preview pv = m_runner.preview(ON_3dPoint::UnsetPoint);
    for (auto* v : m_viewports) v->setPreview(pv);
}

void MainWindow::showUVNWindow()
{
    if (!m_uvnWindow) {
        auto* dlg = new QDialog(this, Qt::Tool);
        dlg->setObjectName(QStringLiteral("moveUVNWindow"));
        dlg->setWindowTitle(QStringLiteral("MoveUVN"));
        dlg->setAttribute(Qt::WA_MacAlwaysShowToolWindow);  // stays up while another app is in front
        auto* grid = new QGridLayout(dlg);
        auto* stepBox = new QDoubleSpinBox(dlg);
        stepBox->setObjectName(QStringLiteral("uvnStep"));
        stepBox->setDecimals(4);
        stepBox->setRange(1e-4, 1e6);
        QSlider* sliders[3];
        QDoubleSpinBox* boxes[3];
        const char* names[3] = {"U", "V", "N"};
        const char* colors[3] = {"#D64045", "#1E9E5A", "#1F6FEB"};
        for (int i = 0; i < 3; ++i) {
            auto* label = new QLabel(QStringLiteral("<b style='color:%1'>%2</b>").arg(QLatin1String(colors[i]), QLatin1String(names[i])), dlg);  // i18n: not shown
            auto* s = new QSlider(Qt::Horizontal, dlg);
            s->setObjectName(QStringLiteral("uvnSlider") + QLatin1String(names[i]));
            s->setRange(-kTicks, kTicks);
            s->setMinimumWidth(200);
            auto* b = new QDoubleSpinBox(dlg);
            b->setObjectName(QStringLiteral("uvnValue") + QLatin1String(names[i]));
            b->setDecimals(4);
            b->setRange(-1e6, 1e6);
            sliders[i] = s, boxes[i] = b;
            grid->addWidget(label, i, 0);
            grid->addWidget(s, i, 1);
            grid->addWidget(b, i, 2);
        }
        // The three moves the sliders stand for. Made after the sliders are (it copies the pointers: made before, it copied
        // unset ones and moving a slider crashed DNURBS; found by the AI working the window, 2026-11-16).
        auto values = [sliders, stepBox] {
            double v[3];
            for (int i = 0; i < 3; ++i) v[i] = sliders[i]->value() * stepBox->value() * 10 / kTicks;
            return std::array<double, 3>{v[0], v[1], v[2]};
        };
        grid->addWidget(new QLabel(qtr("Step"), dlg), 3, 0);
        grid->addWidget(stepBox, 3, 1, 1, 2);
        auto* hint = new QLabel(qtr("Drag a slider: the points move along their own surface's (curve's) U, V or normal, one step when let go.\n"
                                         "Or type a distance in a number box and press Enter. Close the window to finish."), dlg);
        hint->setWordWrap(true);
        hint->setStyleSheet(QStringLiteral("color: #666;"));
        grid->addWidget(hint, 4, 0, 1, 3);

        // Sends a move to the running MoveUVN (it applies it as one undo step), and puts everything back to 0.
        auto apply = [this, sliders, boxes](double u, double v, double n) {
            for (int i = 0; i < 3; ++i) {
                const QSignalBlocker a(sliders[i]), b(boxes[i]);
                sliders[i]->setValue(0);
                boxes[i]->setValue(0);
            }
            dn::uvnLive().u = dn::uvnLive().v = dn::uvnLive().n = 0;
            if (m_runner.runningName() != "MoveUVN") return;
            if (u != 0 || v != 0 || n != 0)
                m_runner.typed("apply " + QString::number(u, 'g', 12).toStdString() + "," + QString::number(v, 'g', 12).toStdString() +
                               "," + QString::number(n, 'g', 12).toStdString());
            refreshUVNPreview();
        };
        for (int i = 0; i < 3; ++i) {
            connect(sliders[i], &QSlider::valueChanged, dlg, [this, values, boxes] {
                const auto v = values();
                for (int k = 0; k < 3; ++k) {
                    const QSignalBlocker block(boxes[k]);
                    boxes[k]->setValue(v[size_t(k)]);
                }
                dn::uvnLive().u = v[0], dn::uvnLive().v = v[1], dn::uvnLive().n = v[2];
                refreshUVNPreview();
            });
            connect(sliders[i], &QSlider::sliderReleased, dlg, [values, apply] {
                const auto v = values();
                apply(v[0], v[1], v[2]);
            });
            // A slider moved by the keyboard (no press and release): applied at once.
            connect(sliders[i], &QSlider::actionTriggered, dlg, [sliders, i, values, apply](int) {
                if (sliders[i]->isSliderDown()) return;
                QMetaObject::invokeMethod(sliders[i], [values, apply] {
                    const auto v = values();
                    apply(v[0], v[1], v[2]);
                }, Qt::QueuedConnection);
            });
            connect(boxes[i], &QDoubleSpinBox::editingFinished, dlg, [boxes, i, apply] {
                const double d = boxes[i]->value();
                if (d == 0) return;
                apply(i == 0 ? d : 0, i == 1 ? d : 0, i == 2 ? d : 0);
            });
        }
        connect(stepBox, &QDoubleSpinBox::valueChanged, dlg, [this](double s) {
            dn::uvnLive().step = s;
            refreshUVNPreview();
        });
        // Closed by the user (its close button or Esc): MoveUVN ends.
        connect(dlg, &QDialog::rejected, this, [this] {
            if (m_uvnClosing) return;
            if (m_runner.runningName() == "MoveUVN") m_runner.input(dn::Input::enter());
        });
        m_uvnWindow = dlg;
        m_uvnStep = stepBox;
    }
    {
        const QSignalBlocker block(m_uvnStep);
        m_uvnStep->setValue(dn::nudgeSteps().distance);
    }
    dn::uvnLive().step = dn::nudgeSteps().distance;
    m_uvnWindow->show();
    m_uvnWindow->raise();
}
