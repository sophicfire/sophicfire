// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card undo_edit_more in the window (docs/commands/undo_edit_more.md): PasteChangeToCurrentLayer (the clipboard is the
// window's), SaveGeometryOnly's file window, SetRedrawOff's stopped viewports with a mark in the status bar, and DragMode's
// button in the status bar (remembered between sessions). The model-side work is in core/UndoEditMore.
#include "MainWindow.h"
#include "Language.h"
#include "AppAwake.h"  // card 56B

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QSettings>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>

#include <QJsonObject>

#ifdef Q_OS_WIN
#include "core/WinPosix.h"
#elif defined(Q_OS_MACOS)
#include <malloc/malloc.h>  // card MEM1
#include <mach/mach.h>
#else
#include <malloc.h>
#include "core/Interrupt.h"
#endif
#include <limits>
#include <unordered_set>

#include "ViewportWidget.h"
#include "core/CacheRegistry.h"  // card MEM1
#include "core/Meshing.h"
#include "core/ToolsFiles.h"

void MainWindow::installUndoEditHooks()
{
    // DragMode: as last left, shown (and changed) on a button in the status bar.
    if (const auto m = dn::dragModeNamed(QSettings().value(QStringLiteral("drag/mode")).toString().toStdString())) dn::setDragMode(*m);
    m_dragModeButton = new QToolButton;
    m_dragModeButton->setObjectName(QStringLiteral("dragModeButton"));
    m_dragModeButton->setAutoRaise(true);
    m_dragModeButton->setPopupMode(QToolButton::InstantPopup);
    // No menu arrow: macOS draws it over the text's end ("Drag: CPlane" is clicked for its list anyway).
    m_dragModeButton->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; width: 0px; }"));
    m_dragModeButton->setToolTip(qtr("DragMode: the direction dragged control points follow the mouse in (click here to change)"));
    auto* menu = new QMenu(m_dragModeButton);
    for (dn::DragMode m : {dn::DragMode::CPlane, dn::DragMode::World, dn::DragMode::View, dn::DragMode::UVN, dn::DragMode::ControlPolygon}) {
        const QString name = QString::fromLatin1(dn::dragModeName(m));
        menu->addAction(name, this, [this, name] {
            if (m_runner.active()) m_runner.input(dn::Input::escape());
            m_runner.start("DragMode", name.toStdString());
        });
    }
    m_dragModeButton->setMenu(menu);
    statusBar()->addWidget(m_dragModeButton);
    dn::dragModeChanged() = [] {
        QSettings().setValue(QStringLiteral("drag/mode"), QString::fromLatin1(dn::dragModeName(dn::dragMode())));
        for (MainWindow* w : MainWindow::windows()) w->updateDragModeButton();
    };
    updateDragModeButton();

    // SetRedrawOff: the viewports stop drawing (Qt drops their updates) until it is on again; a mark says so.
    m_redrawOffLabel = new QLabel(qtr("Redraw off"));
    m_redrawOffLabel->setObjectName(QStringLiteral("redrawOffLabel"));
    m_redrawOffLabel->setStyleSheet(QStringLiteral("QLabel { font-weight: bold; color: #C0392B; }"));
    m_redrawOffLabel->setToolTip(qtr("SetRedrawOff: the views stop redrawing (SetRedrawOn turns it back on; it comes back on by itself when a command or command file ends)"));
    m_redrawOffLabel->setVisible(dn::redrawOff());
    statusBar()->addWidget(m_redrawOffLabel);
    dn::redrawChanged() = [] {
        const bool off = dn::redrawOff();
        for (MainWindow* w : MainWindow::windows()) {
            if (w->m_redrawOffLabel) w->m_redrawOffLabel->setVisible(off);
            for (ViewportWidget* v : w->m_viewports) {
                v->setUpdatesEnabled(!off);
                if (!off) v->update();  // everything that changed meanwhile, drawn once
            }
        }
    };
}

void MainWindow::updateDragModeButton()
{
    if (m_dragModeButton) {
        // The mode's name as shown (the option's value, DragMode=CPlane, stays English).
        const dn::DragMode m = dn::dragMode();
        const QString name = m == dn::DragMode::World ? qtr("World")
                             : m == dn::DragMode::View ? qtr("View")
                             : m == dn::DragMode::UVN ? QStringLiteral("UVN")
                             : m == dn::DragMode::ControlPolygon ? qtr("Control polygon")
                                                                 : qtr("CPlane");
        m_dragModeButton->setText(qtr("Drag: %1", name));
    }
}

void MainWindow::undoEditCommandEnded(const std::string& name)
{
    if (name == "ClearAllMeshes")
        for (ViewportWidget* v : m_viewports) v->update();  // the meshes made again
    if (!dn::redrawOff()) return;
    const bool playing = m_player && m_player->playing();
    if (dn::redrawCommandEnded(name, playing)) say(qtr("Redraw on again."));
    // A command file that turned redraw off: on again once it has stopped (it stops after its last command ends).
    QTimer::singleShot(0, this, [this] {
        if (dn::redrawOff() && !(m_player && m_player->playing()) && dn::redrawCommandEnded(std::string(), false))
            say(qtr("Redraw on again (the command file ended)."));
    });
}

bool MainWindow::runUndoEditWindowCommand(const QString& n)
{
    if (n == u"pastechangetocurrentlayer") {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        static const QString kMime = QStringLiteral("application/x-dnurbs-objects");  // as Paste (runClipboardCommand)
        const QMimeData* md = QGuiApplication::clipboard()->mimeData();
        if (!md || !md->hasFormat(kMime)) {
            say(qtr("There are no geometry objects on the clipboard"));
            return true;
        }
        const QByteArray data = md->data(kMime);
        m_doc.beginUndo("PasteChangeToCurrentLayer");
        const auto ids = dn::pasteToCurrentLayer(m_doc, std::string(data.constData(), size_t(data.size())));
        m_doc.endUndo();
        m_doc.setSelection(ids);
        const auto& layers = m_doc.layers();
        const int cur = m_doc.currentLayer();
        say(qtr("Pasted %1 objects onto the current layer %2")
                .arg(ids.size())
                .arg(cur >= 0 && cur < int(layers.size()) ? QString::fromStdString(layers[size_t(cur)].name) : QString()));
        return true;
    }
    if (n == u"savegeometryonly") {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        const QString suggested = m_path.isEmpty() ? QStringLiteral("Untitled geometry.3dm")
                                                   : QFileInfo(m_path).path() + u'/' + QFileInfo(m_path).completeBaseName() +
                                                         QStringLiteral(" geometry.3dm");
        QString path = QFileDialog::getSaveFileName(this, qtr("Save Geometry Only"), suggested,
                                                    qtr("3DM Models (*.3dm)"));
        if (path.isEmpty()) return true;
        m_runner.start("SaveGeometryOnly", "\"" + path.toStdString() + "\"");
        return true;
    }
    return false;
}

// ---- Card MEM1 (docs/commands/batch59_curved_architecture.md, MEM1 内存不释放) -----------------------------------------
// Deleting a large building and clearing the undo history gave little memory back: the display meshes, wires and
// picking meshes of the deleted objects stayed in their caches until each cache next made something new, the views kept
// their copies on the card until they next drew (a hidden view never).

void MainWindow::memoryDocChanged()
{
    if (!m_memoryTimer) {
        m_memoryTimer = new QTimer(this);
        m_memoryTimer->setSingleShot(true);
        m_memoryTimer->setInterval(1500);  // after the last change of a burst (a command's, a live rebuild's)
        connect(m_memoryTimer, &QTimer::timeout, this, &MainWindow::releaseGoneMemory);
    }
    m_memoryTimer->start();
}

void MainWindow::releaseGoneMemory()
{
    if (m_runner.active()) {  // a command's previews are drawn from geometry not in the model: later
        memoryDocChanged();
        return;
    }
    size_t now = 0;
    for (const MainWindow* w : MainWindow::windows()) now += w->m_doc.objects().size();
    const bool fewer = now < m_memoryObjects;
    m_memoryObjects = now;
    // Objects went (deleted, undone, replaced by an edit): their caches go too, though an undo step may still hold the
    // geometry (made again if it is brought back). Else only the entries of geometry gone altogether.
    std::unordered_set<const ON_Geometry*> inModel;
    if (fewer)
        for (const MainWindow* w : MainWindow::windows()) {
            for (const dn::Object& o : w->m_doc.objects()) inModel.insert(o.geometry.get());
            for (const dn::BlockDefinition& b : w->m_doc.blocks())
                for (const dn::BlockMember& m : b.members) inModel.insert(m.object.geometry.get());
        }
    const dn::KeepGeometry keep =
        fewer ? dn::KeepGeometry([&inModel](const ON_Geometry* g) { return inModel.count(g) != 0; }) : dn::KeepGeometry();
    dn::sweepCaches(keep);
    if (!dn::sweepsHeld()) ViewportWidget::releaseGoneAll();
    // (Handing the freed pages back with malloc_zone_pressure_relief was tried: it changed neither the resident size nor
    // the footprint. The allocator keeps them and the next building reuses them.)
}

void MainWindow::undoDropCheck()
{
    const dn::Document::UndoDrop& d = m_doc.lastUndoDrop();
    if (d.seq == 0 || d.seq == m_undoDropSeen) return;
    m_undoDropSeen = d.seq;
    const QString mb = QString::number(qint64(dn::Document::undoMemoryCap() >> 20));
    const QString line = d.steps == 1 ? qtr("Undo: dropped the oldest step to stay under %1 MB", mb)
                                      : qtr("Undo: dropped the %1 oldest steps to stay under %2 MB", QString::number(qint64(d.steps)), mb);
    say(line);
    statusBar()->showMessage(line, 6000);
}

QJsonObject MainWindow::memoryReport(bool release)
{
    if (release) {
        m_memoryObjects = std::numeric_limits<size_t>::max();  // as after a delete: everything not in the model goes
        releaseGoneMemory();
    }
    QJsonObject out;
#ifdef Q_OS_WIN
    out["rss_mb"] = dn::winposix::residentBytes() / 1048576.0;
    out["footprint_mb"] = dn::winposix::privateBytes() / 1048576.0;
#elif defined(Q_OS_LINUX)
    out["rss_mb"] = out["footprint_mb"] = dn::processMemoryMB();
    const struct mallinfo2 heap = mallinfo2();
    out["malloc_in_use_mb"] = double(heap.uordblks + heap.hblkhd) / 1048576.0;
    out["malloc_allocated_mb"] = double(heap.arena + heap.hblkhd) / 1048576.0;
#else
    mach_task_basic_info_data_t basic{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, task_info_t(&basic), &count) == KERN_SUCCESS)
        out["rss_mb"] = double(basic.resident_size) / 1048576.0;
    task_vm_info_data_t vm{};
    count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, task_info_t(&vm), &count) == KERN_SUCCESS)
        out["footprint_mb"] = double(vm.phys_footprint) / 1048576.0;
    malloc_statistics_t st{};
    malloc_zone_statistics(nullptr, &st);
    out["malloc_in_use_mb"] = double(st.size_in_use) / 1048576.0;
    out["malloc_allocated_mb"] = double(st.size_allocated) / 1048576.0;
#endif
    out["awake"] = dn::awake::held();  // card 56B: kept out of App Nap now (AppAwake.h)
    size_t undoObjects = 0;
    const size_t undoBytes = m_doc.undoBytes(&undoObjects);
    // Card UNDO1: the cap (0: none) and how many old steps it dropped, the latest dropping too.
    const dn::Document::UndoDrop& drop = m_doc.lastUndoDrop();
    out["undo"] = QJsonObject{{"steps", int(m_doc.undoNames().size() + m_doc.redoNames().size())},
                              {"objects", qint64(undoObjects)}, {"bytes", qint64(undoBytes)},
                              {"mb", double(undoBytes) / 1048576.0},
                              {"cap_mb", qint64(dn::Document::undoMemoryCap() >> 20)},
                              {"dropped_steps", qint64(m_doc.undoStepsDropped())},
                              {"last_drop", QJsonObject{{"steps", qint64(drop.steps)},
                                                        {"before_mb", double(drop.bytesBefore) / 1048576.0},
                                                        {"after_mb", double(drop.bytesAfter) / 1048576.0}}}};
    QJsonObject caches;
    for (const dn::CacheUse& u : dn::cacheReport()) {
        const QString name = QString::fromStdString(u.name);
        QJsonObject e = caches.value(name).toObject();
        e["entries"] = e.value("entries").toInteger() + qint64(u.entries);
        e["gone"] = e.value("gone").toInteger() + qint64(u.gone);
        e["bytes"] = e.value("bytes").toInteger() + qint64(u.bytes);
        e["gone_bytes"] = e.value("gone_bytes").toInteger() + qint64(u.goneBytes);
        caches[name] = e;
    }
    const auto card = ViewportWidget::cardUseAll();
    const auto split = ViewportWidget::cardSplitAll();  // 2026-12-23: faces and wires apart, and in how many views
    caches["views on the card"] = QJsonObject{{"entries", qint64(card.first)}, {"bytes", qint64(card.second)}, {"faces_bytes", qint64(split[0])},
                                              {"wires_bytes", qint64(split[1])}, {"views", qint64(split[2])}};
    out["caches"] = caches;
    out["objects"] = qint64(m_doc.objects().size());
    return out;
}
