// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71E (docs/commands/batch71_blender_unreal.md, "71E 资产库"): the Asset Library panel. It opens with the category
// tree (all, each kind with its categories) and the grid; search filters it by Chinese, English and tags; the tree and
// the source pick narrow it; a double click shows the description; the grid drags an asset's key; thumbnails are drawn
// (into a scratch cache) and shown. A node group asset dropped on the node editor becomes a subnet node.
// Called from the panel tests' main (tests/test_layers_panel.cpp); DNURBS_PANEL_71E=1 runs it alone.
#include <QApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QStandardPaths>
#include <QTreeWidget>
#include <cstdio>
#include <memory>

#include "AssetLibraryPanel.h"
#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "core/Assets.h"
#include "core/Document.h"
#include "core/nodes/Subnet.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_asset_library_71e.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

QString scratchDir(const QString& name)
{
    QDir d(QDir::tempPath() + QStringLiteral("/sf71e_panel/") + name);
    d.removeRecursively();
    QDir().mkpath(d.path());
    return d.path();
}
}  // namespace

void assetLibraryPanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    namespace as = dn::assets;
    const QString user = scratchDir(QStringLiteral("user")), cache = scratchDir(QStringLiteral("thumbs"));
    dn::Document doc;
    // One of the user's own, one of the document's.
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0),   ON_3dPoint(100, 0, 0),   ON_3dPoint(100, 100, 0),   ON_3dPoint(0, 100, 0),
                       ON_3dPoint(0, 0, 100), ON_3dPoint(100, 0, 100), ON_3dPoint(100, 100, 100), ON_3dPoint(0, 100, 100)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    const dn::ObjectId box = doc.add(*b);
    as::SaveRequest q;
    q.name = "Cube seat";
    q.nameZh = "方墩";
    q.tags = {"seat", "墩"};
    q.ids = {box};
    std::string why;
    CHECK(as::save(doc, q, user.toStdString(), &why).has_value());
    q.name = "Kept cube";
    q.nameZh = "文档方块";
    q.toDocument = true;
    CHECK(as::save(doc, q, user.toStdString(), &why).has_value());

    int thumbCalls = 0;
    AssetLibraryPanel::Hooks h;
    h.load = [&] { return as::load(user.toStdString(), &doc); };
    h.thumbnail = [&](const as::Asset& a) {
        ++thumbCalls;
        return QString::fromStdString(as::thumbnailFile(a, &doc, cache.toStdString()));
    };
    int saves = 0;
    h.saveSelection = [&] { ++saves; };
    h.say = [](const QString&) {};
    auto panel = std::make_unique<AssetLibraryPanel>(h);
    panel->resize(820, 560);
    panel->show();
    QApplication::processEvents();

    // Opens: the tree (all + 9 kinds: card 71F added node tools), the grid with every asset.
    const int total = int(panel->library().assets.size());
    CHECK(total >= 30);
    CHECK(panel->tree()->topLevelItemCount() == 10);
    CHECK(panel->grid()->count() == total);
    CHECK(panel->shownKeys().contains(QStringLiteral("user:cube-seat")) && panel->shownKeys().contains(QStringLiteral("document:kept-cube")));

    // Search filters: Chinese, English, tags; every word.
    panel->setSearch(QStringLiteral("窗"));
    QStringList keys = panel->shownKeys();
    CHECK(keys.contains(QStringLiteral("builtin:punched-window")) && keys.contains(QStringLiteral("builtin:french-window")) &&
          !keys.contains(QStringLiteral("builtin:bench")));
    panel->setSearch(QStringLiteral("tree"));
    keys = panel->shownKeys();
    // The trees first ("street furniture" holds "tree" too, after them).
    CHECK(keys.size() >= 2 && keys.mid(0, 2).contains(QStringLiteral("builtin:tree-round")) && keys.mid(0, 2).contains(QStringLiteral("builtin:tree-conifer")));
    panel->setSearch(QStringLiteral("墩"));  // the user's and the document's (both tagged so), none built in
    CHECK(panel->shownKeys() == (QStringList{QStringLiteral("user:cube-seat"), QStringLiteral("document:kept-cube")}));
    panel->setSearch(QStringLiteral("文档方块"));
    CHECK(panel->shownKeys() == QStringList{QStringLiteral("document:kept-cube")});
    panel->setSearch(QStringLiteral("nothing at all here"));
    CHECK(panel->grid()->count() == 0);
    panel->searchBox()->clear();
    CHECK(panel->grid()->count() == total);

    // The tree and the source narrow it.
    panel->setFilter(QStringLiteral("material"));
    CHECK(panel->grid()->count() == 6);
    panel->setFilter(QStringLiteral("component/Doors"));
    CHECK(panel->grid()->count() == 2);
    panel->setFilter(QString());
    panel->setSource(QStringLiteral("document"));
    CHECK(panel->shownKeys() == QStringList{QStringLiteral("document:kept-cube")});
    panel->setSource(QString());

    // A double click shows its description.
    panel->showDescription(QStringLiteral("builtin:bench"));
    CHECK(panel->descriptionText().contains(QStringLiteral("1800")));

    // The grid drags an asset's key.
    panel->grid()->setCurrentRow(0);
    const QString first = panel->shownKeys().front();
    std::unique_ptr<QMimeData> mime(panel->grid()->model()->mimeData({panel->grid()->currentIndex()}));
    CHECK(mime && QString::fromUtf8(mime->data(AssetLibraryPanel::mimeType())) == first);

    // Thumbnails: drawn once into the cache, shown.
    panel->loadThumbnails();
    CHECK(panel->thumbnailsShown() == total);
    CHECK(QDir(cache).entryList({QStringLiteral("*.png")}).size() >= total);
    const int calls = thumbCalls;
    panel->refresh();
    panel->loadThumbnails();
    CHECK(thumbCalls == calls);  // kept from the first time
    CHECK(panel->thumbnailsShown() == total);

    // A node group dropped on the node editor's canvas becomes a subnet node.
    NodeEditorWindow::Hooks eh;
    eh.model = [&]() -> const dn::Document& { return doc; };
    eh.modelSelection = [&] { return doc.selected(); };
    eh.graphChanged = [](const std::string&) {};
    eh.previewChanged = [] {};
    auto ed = std::make_unique<NodeEditorWindow>(eh);
    ed->resize(900, 600);
    ed->show();
    QApplication::processEvents();
    const as::Library lib = as::load(user.toStdString(), &doc);
    NodeEditorWindow::assetLookup() = [&](const QString& key) -> std::optional<as::Asset> {
        if (const as::Asset* a = lib.find(key.toStdString())) return *a;
        return std::nullopt;
    };
    const size_t before = ed->graph().nodes().size();
    QMimeData drop;
    drop.setData(AssetLibraryPanel::mimeType(), QByteArrayLiteral("builtin:hex-cells"));
    NodeCanvas* canvas = ed->canvas();
    const QPointF at(200, 150);
    QDragEnterEvent enter(at.toPoint(), Qt::CopyAction, &drop, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas->viewport(), &enter);
    CHECK(enter.isAccepted());
    QDropEvent dropEv(at, Qt::CopyAction, &drop, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas->viewport(), &dropEv);
    QApplication::processEvents();
    CHECK(ed->graph().nodes().size() == before + 1);
    bool subnet = false;
    for (const auto& n : ed->graph().nodes()) subnet = subnet || (dn::nodes::isSubnetNode(n) && n.prop("name") == "Hex cells");
    CHECK(subnet);
    // Not a node group: no node.
    QMimeData other;
    other.setData(AssetLibraryPanel::mimeType(), QByteArrayLiteral("builtin:bench"));
    QDropEvent dropBench(at, Qt::CopyAction, &other, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas->viewport(), &dropBench);
    CHECK(ed->graph().nodes().size() == before + 1);
    NodeEditorWindow::assetLookup() = nullptr;
    ed->close();
    (void)saves;
}
