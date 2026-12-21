// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Files dragged in from Finder onto the window (2026-11-22, the user: "这个文件拖过去应该能实现打开、导入、插入").
// A .3dm asks what to do with it: Open (after asking about unsaved changes), Insert (as a block, then where to put
// it), or Import (its objects into this model). Other model files import. A .dnnodes node graph opens in the node
// editor. Several files at once: the .3dm question is asked once for all of them (Open only when there is one).
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QMenu>
#include <QMimeData>
#include <QUrl>

#include "DwgConverter.h"
#include "Language.h"
#include "MainWindow.h"
#include "NodeEditor.h"

namespace {

QStringList droppedFiles(const QMimeData* mime)
{
    QStringList out;
    if (!mime || !mime->hasUrls()) return out;
    for (const QUrl& u : mime->urls())
        if (u.isLocalFile() && QFileInfo(u.toLocalFile()).isFile()) out << u.toLocalFile();
    return out;
}

bool isSuffix(const QString& path, std::initializer_list<const char*> suffixes)
{
    const QString s = QFileInfo(path).suffix().toLower();
    for (const char* x : suffixes)
        if (s == QLatin1String(x)) return true;
    return false;
}

}  // namespace

void MainWindow::dragEnterEvent(QDragEnterEvent* event)
{
    if (assetDragEnter(event)) return;  // card 71E: an asset from the Asset Library (MainWindowAssets.cpp)
    if (!droppedFiles(event->mimeData()).isEmpty()) event->acceptProposedAction();
    else QMainWindow::dragEnterEvent(event);
}

void MainWindow::dropEvent(QDropEvent* event)
{
    if (assetDrop(event)) return;  // card 71E: placed at the pointer, on the face below
    const QStringList files = droppedFiles(event->mimeData());
    if (files.isEmpty()) return QMainWindow::dropEvent(event);
    event->acceptProposedAction();
    QStringList models, graphs;
    for (const QString& f : files) (isSuffix(f, {"dnnodes"}) ? graphs : models) << f;

    for (const QString& g : graphs) {
        NodeEditorWindow* ed = nodeEditor(true);
        QString error;
        if (!ed->loadFrom(g, &error)) say(qtr("Could not open %1: %2").arg(QFileInfo(g).fileName(), error));
        else say(qtr("Node graph %1 opened in the node editor.").arg(QFileInfo(g).fileName()));
        ed->show();
        ed->raise();
        ed->activateWindow();
    }
    if (models.isEmpty()) return;

    // What to do with the models: a .3dm, .dxf, .dwg or .skp asks (card DWG-A: a drawing opens or imports); other formats import.
    enum class Do { Open, Insert, Import, Cancel } what = Do::Import;
    const bool any3dm = std::any_of(models.begin(), models.end(), [](const QString& f) { return isSuffix(f, {"3dm"}); });
    const bool anyDrawing = std::any_of(models.begin(), models.end(), [](const QString& f) { return isSuffix(f, {"dxf", "dwg", "skp"}); });
    if (any3dm || anyDrawing) {
        QMenu menu(this);
        QAction* open = models.size() == 1 ? menu.addAction(qtr("Open")) : nullptr;
        QAction* insert = any3dm ? menu.addAction(qtr("Insert (as a block)")) : nullptr;
        QAction* import = menu.addAction(qtr("Import (objects into this model)"));
        menu.addSeparator();
        menu.addAction(qtr("Cancel"));
        QAction* chosen = menu.exec(mapToGlobal(event->position().toPoint()));
        what = chosen == nullptr ? Do::Cancel : chosen == open ? Do::Open : chosen == insert ? Do::Insert : chosen == import ? Do::Import : Do::Cancel;
    }
    if (what == Do::Cancel) return;
    if (std::any_of(models.begin(), models.end(), [](const QString& f) { return isSuffix(f, {"dwg"}); }) && !dn::dwg::available()) {
        showNoDwgConverter();  // card DWG-A: a DWG needs the user's converter
        return;
    }
    if (what == Do::Open) {
        if (maybeSave()) openFile(models.front());
        return;
    }
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    if (what == Do::Insert) {
        // Insert asks where to put it (click or type a point); one file at a time, the others import.
        const QString first = models.takeFirst();
        for (const QString& f : models) m_runner.start("Import", "\"" + f.toStdString() + "\"");
        m_runner.start("Insert", "\"" + first.toStdString() + "\"");
        return;
    }
    for (const QString& f : models) m_runner.start("Import", "\"" + f.toStdString() + "\"");
}
