// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The progress of long work (QuadRemesh, ShrinkWrap; docs/commands/remesh_ngons.md): a window with a bar and Cancel,
// shown once the work has taken half a second.
#include "MainWindow.h"

#include "ControlServer.h"
#include "core/Interrupt.h"

#include <algorithm>

#include <QCoreApplication>
#include <QJsonObject>
#include <QProgressDialog>

bool MainWindow::showProgress(const std::string& what, double fraction)
{
    // An AI client's request that comes during this call is answered inside it (handleControlRequest): the progress
    // window turns the event loop itself when its value is set, and it is turned once more below. Reads are answered,
    // Escape sets m_stopComputing, anything else is refused with what the work is at.
    struct Inside {
        int& n;
        explicit Inside(int& count) : n(count) { ++n; }
        ~Inside() { --n; }
    } inside(m_inProgressEvents);
    if (!m_progress) {
        m_progress = new QProgressDialog(this);
        m_progress->setWindowModality(Qt::WindowModal);
        m_progress->setMinimumDuration(500);
        m_progress->setRange(0, 1000);
        m_progress->setAutoReset(false);
        m_progress->setAutoClose(false);
        m_computeTimer.start();
        m_stopComputing = false;  // before the first value is set: setting it turns the event loop
        m_progress->setValue(0);
    }
    m_computeWhat = QString::fromStdString(what);
    m_computeFraction = std::clamp(fraction, 0.0, 1.0);
    m_progress->setLabelText(QString::fromStdString(what) + QStringLiteral("…"));
    if (fraction >= 1) {
        m_stopComputing = false;  // asked to stop as the work ended: nothing is left to stop, and the next work is not stopped for it
        m_progress->reset();
        m_progress->hide();
        m_progress->deleteLater();
        m_progress = nullptr;
        return true;
    }
    m_progress->setValue(int(std::clamp(fraction, 0.0, 1.0) * 999));
    // 2026-12-24: an AI client that asked for progress is told the same (ControlServer::progress).
    if (m_control) m_control->progress(QString::fromStdString(what), std::clamp(fraction, 0.0, 1.0));
    QCoreApplication::processEvents();
    // 2026-12-25: a headless Sophicfire near its memory limit stops the work as Cancel does (MainWindowHeadless.cpp).
    if (m_progress->wasCanceled() || m_stopComputing || dn::memoryStopAsked()) {
        m_stopComputing = false;
        m_progress->hide();
        m_progress->deleteLater();
        m_progress = nullptr;
        return false;
    }
    return true;
}

bool MainWindow::isProgressWindow(const QObject* w) const { return w && w == m_progress; }

QJsonObject MainWindow::computingNow() const
{
    if (m_inProgressEvents <= 0 || !m_progress) return {};
    const double seconds = m_computeTimer.isValid() ? double(m_computeTimer.elapsed()) / 1000.0 : 0;
    QJsonObject o{{"command", m_runner.active() ? QString::fromStdString(m_runner.runningName()) : QString()},
                  {"what", m_computeWhat},
                  {"percent", qRound(m_computeFraction * 100)},
                  {"seconds", qRound(seconds)}};
    // No seconds left: commands' percents do not run evenly (QuadRemesh at 30% after 6 s of some 80), and a guess from
    // them was four times off.
    if (m_stopComputing) o["stopping"] = true;
    return o;
}

QString MainWindow::computingWords(const QJsonObject& c)
{
    // i18n: as is (for the AI client)
    const QString command = c.value(QStringLiteral("command")).toString();
    QString s = QStringLiteral("%1 is computing (%2, %3%, %4 s so far").arg(command.isEmpty() ? QStringLiteral("Sophicfire") : command, c.value(QStringLiteral("what")).toString())
                    .arg(c.value(QStringLiteral("percent")).toInt()).arg(c.value(QStringLiteral("seconds")).toInt());
    return s + QLatin1Char(')');
}
