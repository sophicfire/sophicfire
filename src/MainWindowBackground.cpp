// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// 2026-12-30 (a user's report, docs/commands/feedback_0_5_0.md section 5): work that takes seconds on a large model
// (writing the file, an AI client's check) done off the main thread, which every window shares: while one saved, none
// of them answered. The work reads a copy of the document (its geometry shared, never changed once added).
#include "MainWindow.h"

#include <exception>

#include <QCloseEvent>
#include <QCoreApplication>
#include <QEventLoop>
#include <QProgressDialog>
#include <QThread>
#include <QTimer>

namespace {
// A busy window without Cancel: it stays until the work is done, whatever is pressed.
class BusyWindow : public QProgressDialog {
public:
    explicit BusyWindow(QWidget* parent) : QProgressDialog(parent) {}
    void reject() override {}

protected:
    void closeEvent(QCloseEvent* e) override { e->ignore(); }
};
constexpr int kQuickMs = 60;   // done by then: nobody noticed, and no event was let in
constexpr int kShowMs = 500;
}  // namespace

void MainWindow::workInBackground(const QString& what, const std::function<void()>& work)
{
    // Headless there is no window to keep alive; inside other long work its own progress window is up already.
    if (headless() || m_progress || m_inProgressEvents > 0) {
        work();
        return;
    }
    std::exception_ptr thrown;
    const std::unique_ptr<QThread> thread(QThread::create([&] {
        try {
            work();
        } catch (...) {
            thrown = std::current_exception();
        }
    }));
    thread->setStackSize(16 << 20);  // as deep as the main thread may go (a thread of its own gets half a megabyte)
    thread->start();
    if (!thread->wait(kQuickMs)) {
        ++m_inProgressEvents;
        m_workingInBackground = true;
        m_computeTimer.start();
        m_computeWhat = what;
        m_computeFraction = 0;
        BusyWindow busy(this);
        busy.setObjectName(QStringLiteral("busy"));
        busy.setWindowModality(Qt::WindowModal);
        busy.setMinimumDuration(1 << 30);  // shown below, not by itself
        busy.setCancelButton(nullptr);
        busy.setRange(0, 0);
        busy.setLabelText(what + QStringLiteral("…"));
        busy.reset();
        m_progress = &busy;
        QEventLoop loop;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
            if (thread->isFinished()) loop.quit();
            else if (!busy.isVisible() && m_computeTimer.elapsed() > kShowMs - kQuickMs) loop.quit();
        });
        poll.start(15);
        // Until the busy window is up (it keeps this window's keys and clicks out) all keys and clicks wait in the queue.
        loop.exec(QEventLoop::ExcludeUserInputEvents);
        if (!thread->isFinished()) {
            busy.show();
            loop.exec();
        }
        thread->wait();  // the loops also end when the program quits
        m_progress = nullptr;
        m_workingInBackground = false;
        --m_inProgressEvents;
    }
    if (thrown) std::rethrow_exception(thrown);
}
