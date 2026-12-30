// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71E (docs/commands/batch71_blender_unreal.md, "71E 资产库"): the asset library in the window.
//   - AssetLibrary: the Asset Library window (AssetLibraryPanel.h); Window > Panels > Asset Library.
//   - An asset dropped on a viewport: placed at the pointer, seated on the face below (core/Assets.h's ray test on the
//     export meshes; nothing hit: on the construction plane). A style runs FormStyle / ArchStyle on the object below; a
//     node group goes to the node editor (dropped on the node editor's canvas it lands there).
//   - SaveAsAsset (and the library's right-click): the selected objects saved as an asset, name and category asked.
//   - MCP's assets tool (cmd assets): op=list | find (Read Only), op=place | save (Modeling), each change one undo step
//     marked [AI]. The control channel's assets_ui (tests and pictures only): open the window, grab it, drop at a pixel.
// The user's assets live in <settings folder>/assets (DNURBS_SETTINGS_DIR, else the application's data folder), the
// thumbnails drawn for every asset in <settings folder>/asset_thumbs.
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFormLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

#include "AssetLibraryPanel.h"
#include "MaterialsPanel.h"
#include "ControlServer.h"
#include "Language.h"
#include "MainWindow.h"
#include "NodeEditor.h"
#include "ViewportWidget.h"
#include "core/Assets.h"
#include "core/Picking.h"
#include "core/nodes/Subnet.h"

namespace as = dn::assets;

namespace {

QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }  // i18n: as is (for the AI client)
QString q(const std::string& s) { return QString::fromStdString(s); }

QString settingsBase()
{
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    return !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}
QString userFolder() { return QDir(settingsBase()).filePath(QStringLiteral("assets")); }
QString thumbFolder() { return QDir(settingsBase()).filePath(QStringLiteral("asset_thumbs")); }

QJsonArray strings(const std::vector<std::string>& v)
{
    QJsonArray a;
    for (const auto& s : v) a.append(q(s));
    return a;
}

QJsonArray point(const ON_3dPoint& p) { return {p.x, p.y, p.z}; }

QJsonObject assetJson(const as::Asset& a, bool full)
{
    QJsonObject o{{"key", q(a.key())},          {"id", q(a.id)},           {"kind", q(a.kind)},
                  {"name", q(a.name)},          {"name_zh", q(a.nameZh)},  {"category", q(a.category)},
                  {"category_zh", q(a.categoryZh)}, {"tags", strings(a.tags)}, {"source", q(as::sourceName(a.origin))}};
    if (full) {
        o["description"] = q(a.description);
        o["description_zh"] = q(a.descriptionZh);
        o["author"] = q(a.author);
        o["from"] = q(a.source);
        if (const as::KindInfo* k = as::kind(a.kind)) o["placing"] = k->waitsFor.empty() ? q(k->howPlaced) : QStringLiteral("comes with ") + q(k->waitsFor);
    }
    return o;
}

std::optional<ON_3dPoint> pointOf(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (a.size() < 2 || !a[0].isDouble() || !a[1].isDouble()) return std::nullopt;
    return ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a.size() > 2 ? a[2].toDouble() : 0.0);
}

}  // namespace

// ---------------------------------------------------------------- the window

bool MainWindow::runAssetsCommand(const QString& name)
{
    const QString n = name.trimmed();
    if (n.compare(QStringLiteral("AssetLibrary"), Qt::CaseInsensitive) == 0) {
        showAssetLibrary();
        say(qtr("Asset Library: drag an asset onto a viewport to place it on the face below, or onto the node editor; double-click to read about it."));
        return true;
    }
    if (n.compare(QStringLiteral("SaveAsAsset"), Qt::CaseInsensitive) == 0) {
        saveSelectionAsAsset();
        return true;
    }
    // Card 77N: "SaveAsAsset Desk lamp Category=Lamps": saved with no window (an AI's line stopped at the window).
    if (n.startsWith(QStringLiteral("SaveAsAsset "), Qt::CaseInsensitive)) {
        saveSelectionAsAsset(n.mid(12).trimmed());
        return true;
    }
    return false;
}

void MainWindow::showAssetLibrary(bool show)
{
    if (!m_assetWindow) {
        auto* w = new QWidget(this, Qt::Tool);
        w->setObjectName(QStringLiteral("assetLibraryWindow"));
        w->setWindowTitle(qtr("Asset Library"));
        w->setAttribute(Qt::WA_DeleteOnClose, false);
        auto* lay = new QVBoxLayout(w);
        lay->setContentsMargins(0, 0, 0, 0);
        AssetLibraryPanel::Hooks h;
        h.load = [this] {
            as::Library lib = as::load(userFolder().toStdString(), &m_doc);
            return lib;
        };
        h.thumbnail = [this](const as::Asset& a) { return q(as::thumbnailFile(a, &m_doc, thumbFolder().toStdString())); };
        h.saveSelection = [this] { saveSelectionAsAsset(); };
        // Card 77K: the user's own assets renamed or removed from the grid's menu (the same as assets op=rename / remove).
        h.rename = [this](const QString& key, const QString& name, const QString& nameZh) {
            const QJsonObject r = mcpAssetsRequest({{"op", "rename"}, {"asset", key}, {"name", name}, {"name_zh", nameZh}});
            if (!r.value(QStringLiteral("ok")).toBool()) say(r.value(QStringLiteral("error")).toString());
        };
        h.remove = [this](const QString& key) {
            const QJsonObject r = mcpAssetsRequest({{"op", "remove"}, {"asset", key}});
            if (!r.value(QStringLiteral("ok")).toBool()) say(r.value(QStringLiteral("error")).toString());
        };
        h.placeOnSelection = [this](const QString& key) {
            const auto sel = m_doc.selected();
            if (sel.empty()) return say(qtr("Select the object to place it on first."));
            const dn::Object* o = m_doc.find(sel.front());
            if (!o || !o->geometry) return;
            const ON_BoundingBox b = o->geometry->BoundingBox();
            const ON_3dPoint top(0.5 * (b.m_min.x + b.m_max.x), 0.5 * (b.m_min.y + b.m_max.y), b.m_max.z);
            const auto spot = as::spotOn(m_doc, o->id, top);
            const QJsonObject r = spot ? placeAssetAt(key, spot->point, spot->normal, spot->host, false)
                                       : placeAssetAt(key, top, ON_3dVector::ZAxis, o->id, false);
            if (!r.value(QStringLiteral("ok")).toBool()) say(r.value(QStringLiteral("error")).toString());
        };
        h.say = [this](const QString& s) { say(s); };
        m_assetPanel = new AssetLibraryPanel(h, w);
        lay->addWidget(m_assetPanel);
        w->resize(860, 600);
        m_assetWindow = w;
        // The node editor's canvas finds dropped assets here.
        NodeEditorWindow::assetLookup() = [this](const QString& key) -> std::optional<as::Asset> {
            const as::Library lib = as::load(userFolder().toStdString(), &m_doc);
            if (const as::Asset* a = lib.find(key.toStdString())) return *a;
            return std::nullopt;
        };
        connect(w, &QObject::destroyed, [] { NodeEditorWindow::assetLookup() = nullptr; });
    } else if (m_assetPanel) {
        m_assetPanel->refresh();
    }
    if (!show) return;
    m_assetWindow->show();
    m_assetWindow->raise();
    m_assetWindow->activateWindow();
}

QStringList MainWindow::viewportObjectMenu(ViewportWidget* v, const QPointF& screen, bool show)
{
    // Card 77K (71E's leftover): a right click is Enter (as in Rhino), so the object's own menu is on Shift + right click.
    if (m_runner.active()) {
        m_runner.input(dn::Input::enter());
        return {};
    }
    const ON_2dPoint at(screen.x(), screen.y());
    // As the window's picking does (MainWindow.cpp projectorFor): nothing behind the camera or cut away.
    const dn::Projector project = [v](const ON_3dPoint& p) {
        if (!v->inFrontOfCamera(p) || v->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        const QPointF s = v->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
    const dn::ObjectId id = v->facesHide()
                                ? dn::pickShaded(m_doc, project, [v](const ON_3dPoint& q) { return v->distanceFromViewer(q); }, at, 6.0)
                                : dn::pickNearest(m_doc, project, at, 6.0);
    if (!id) {
        say(qtr("No object under the cursor (Shift + right click on an object for its menu)."));
        return {};
    }
    // Shown without waiting for it (popup, not exec), as the snap menu: it opens from the button's release.
    auto* menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("viewportObjectMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    connect(menu->addAction(qtr("Save as Asset...")), &QAction::triggered, this, [this, id] {
        if (!m_doc.find(id)) return;
        if (!m_doc.isSelected(id)) m_doc.setSelection({id});
        saveSelectionAsAsset();
    });
    connect(menu->addAction(qtr("Asset Library")), &QAction::triggered, this, [this] { showAssetLibrary(); });
    QStringList entries;
    for (QAction* a : menu->actions()) entries << a->text();
    if (show) menu->popup(v->mapToGlobal(screen.toPoint()));
    else delete menu;
    return entries;
}

void MainWindow::saveSelectionAsAsset(const QString& typed)
{
    const auto sel = m_doc.selected();
    if (sel.empty()) {
        say(qtr("SaveAsAsset: select the objects to save as an asset first."));
        return;
    }
    auto store = [&](const as::SaveRequest& r) {
        std::string why;
        const auto saved = as::save(m_doc, r, userFolder().toStdString(), &why);
        if (!saved) {
            say(qtr("Not saved as an asset: %1", q(why)));
            return;
        }
        say(qtr("Saved as the asset %1 (%2).", q(saved->shownName(false)), q(saved->key())));
        if (m_assetPanel) m_assetPanel->refresh();
        if (m_materialsPanel) m_materialsPanel->reloadSaved();  // card THREE-MAT2: its Saved Materials
    };
    if (!typed.isEmpty()) {
        as::SaveRequest r;
        r.kind = "object";
        QString name = typed;
        static const QRegularExpression category(QStringLiteral("(?:^|\\s)Category=(\"[^\"]*\"|\\S+)"), QRegularExpression::CaseInsensitiveOption);
        if (const auto m = category.match(name); m.hasMatch()) {
            r.category = m.captured(1).remove(u'"').trimmed().toStdString();
            name.remove(m.capturedStart(), m.capturedLength());
        }
        name = name.trimmed();
        if (name.startsWith(u"Name=", Qt::CaseInsensitive)) name = name.mid(5);
        r.name = name.remove(u'"').trimmed().toStdString();
        r.ids = sel;
        if (r.name.empty()) return say(qtr("SaveAsAsset: type the asset's name after it (SaveAsAsset Desk lamp Category=Lamps)."));
        return store(r);
    }
    if (headless()) {
        say(qtr("SaveAsAsset asks for a name: through MCP use assets op=save."));
        return;
    }
    QDialog d(this);
    d.setWindowTitle(qtr("Save as Asset"));
    auto* form = new QFormLayout;
    auto* name = new QLineEdit(&d);
    auto* nameZh = new QLineEdit(&d);
    auto* category = new QLineEdit(&d);
    auto* tags = new QLineEdit(&d);
    auto* about = new QPlainTextEdit(&d);
    about->setFixedHeight(64);
    auto* kind = new QComboBox(&d);
    kind->addItem(qtr("Objects"), QStringLiteral("object"));
    kind->addItem(qtr("Block (copies share one definition)"), QStringLiteral("block"));
    kind->addItem(qtr("Material (from its colour)"), QStringLiteral("material"));
    auto* where = new QComboBox(&d);
    where->addItem(qtr("My library (every model)"), false);
    where->addItem(qtr("This document"), true);
    tags->setPlaceholderText(qtr("words, separated by commas"));
    category->setPlaceholderText(qtr("Mine"));
    form->addRow(qtr("Name"), name);
    form->addRow(qtr("Chinese name"), nameZh);
    form->addRow(qtr("Category"), category);
    form->addRow(qtr("Tags"), tags);
    form->addRow(qtr("Description"), about);
    form->addRow(qtr("Kind"), kind);
    form->addRow(qtr("Save to"), where);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &d);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    auto* lay = new QVBoxLayout(&d);
    lay->addLayout(form);
    lay->addWidget(buttons);
    if (const dn::Object* o = m_doc.find(sel.front()); o && !o->name.empty()) name->setText(q(o->name));
    if (d.exec() != QDialog::Accepted) return;
    as::SaveRequest r;
    r.kind = kind->currentData().toString().toStdString();
    r.name = name->text().trimmed().toStdString();
    r.nameZh = nameZh->text().trimmed().toStdString();
    // A Chinese category goes to category_zh as well, so the tree shows it either way.
    r.category = category->text().trimmed().toStdString();
    for (const QString& t : tags->text().split(QRegularExpression(QStringLiteral("[,，;；]")), Qt::SkipEmptyParts)) r.tags.push_back(t.trimmed().toStdString());
    r.description = about->toPlainText().trimmed().toStdString();
    r.ids = sel;
    r.toDocument = where->currentData().toBool();
    store(r);
}

// ---------------------------------------------------------------- placing

QJsonObject MainWindow::placeAssetAt(const QString& key, const ON_3dPoint& p, const ON_3dVector& n, dn::ObjectId host, bool ai)
{
    const as::Library lib = as::load(userFolder().toStdString(), &m_doc);
    const as::Asset* a = lib.find(key.toStdString());
    if (!a) return fail(QStringLiteral("No asset \"%1\" (assets op=find query=... finds them by name).").arg(key));
    as::Spot at;
    at.point = p;
    at.normal = n;
    at.host = host;
    const QString label = q(a->shownName(dn::currentLanguage().startsWith(QLatin1String("zh"))));
    if (a->kind == "node_group") {
        NodeEditorWindow* ed = nodeEditor(true);
        if (!ed) return fail(QStringLiteral("The node editor could not be opened."));
        if (!headless()) {
            ed->show();
            ed->raise();
        }
        QString why;
        const dn::nodes::NodeId id = ed->addAssetNode(*a, nullptr, &why);
        if (!id) return fail(why);
        say(qtr("%1 added to the node editor as a node.", label));
        return {{"ok", true}, {"asset", q(a->key())}, {"node", qint64(id)}, {"said", QStringLiteral("Node group %1 added to the node editor (node %2).").arg(q(a->name)).arg(id)}};
    }
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    if (a->kind == "node_tool") {  // card 71F: the tool's command, on the object below when it takes objects
        const as::Placed r = as::place(m_doc, *a, at);
        if (!r.ok) return fail(q(r.why));
        if (r.host) m_doc.setSelection({r.host});
        m_runner.start(r.command);
        for (auto* v : m_viewports) v->update();
        return {{"ok", true}, {"asset", q(a->key())}, {"host", qint64(r.host)}, {"command", q(r.command)}, {"said", q(r.said)},
                {"running", q(m_runner.runningName())}};
    }
    if (a->kind == "style") {
        const as::Placed r = as::place(m_doc, *a, at);
        if (!r.ok) return fail(q(r.why));
        m_doc.clearSelection();
        m_doc.select(r.host);
        const QString cmd = q(r.command);
        m_runner.start(cmd.section(u' ', 0, 0).toStdString(), cmd.section(u' ', 1).toStdString());
        for (auto* v : m_viewports) v->update();
        return {{"ok", true}, {"asset", q(a->key())}, {"host", qint64(r.host)}, {"command", cmd}, {"said", q(r.said)}};
    }
    const std::string step = std::string(ai ? "[AI] " : "") + "Place asset " + a->shownName(false);
    m_doc.beginUndo(step);
    const as::Placed r = as::place(m_doc, *a, at, &lib);
    if (r.ok) m_doc.endUndo();
    else m_doc.cancelUndo();
    for (auto* v : m_viewports) v->update();
    if (!r.ok) return fail(q(r.why));
    if (a->kind == "object" || a->kind == "block" || a->kind == "component") {
        m_doc.clearSelection();
        for (dn::ObjectId id : r.ids) m_doc.select(id);
    }
    say(qtr("Placed %1.", label) + QStringLiteral(" ") + q(r.said));
    QJsonArray ids;
    for (dn::ObjectId id : r.ids) ids.append(qint64(id));
    return {{"ok", true}, {"asset", q(a->key())}, {"ids", ids}, {"host", qint64(r.host)}, {"point", point(at.point)},
            {"normal", point(ON_3dPoint(at.normal))}, {"said", q(r.said)}};
}

namespace {

// The spot a viewport pixel points at: the nearest face hit, else the construction plane.
std::optional<as::Spot> spotAt(const dn::Document& doc, const ViewportWidget* vp, const QPointF& local)
{
    ON_Line ray = vp->viewRay(local);
    // A parallel view's ray starts on its view plane: from far behind it, so what lies before the plane is hit too.
    if (vp->view() != ViewportWidget::View::Perspective) {
        ON_3dVector d = ray.Direction();
        d.Unitize();
        ray.from -= d * 1e9;
    }
    if (auto hit = as::rayHit(doc, ray)) return hit;
    const ON_Plane cp = vp->cplane();
    double t = 0;
    if (!ON_Intersect(ray, cp, &t)) return std::nullopt;
    as::Spot s;
    s.point = ray.PointAt(t);
    s.normal = cp.zaxis;
    return s;
}

}  // namespace

bool MainWindow::assetDragEnter(QDragEnterEvent* e)
{
    if (!e->mimeData() || !e->mimeData()->hasFormat(AssetLibraryPanel::mimeType())) return false;
    e->acceptProposedAction();
    return true;
}

bool MainWindow::assetDrop(QDropEvent* e)
{
    if (!e->mimeData() || !e->mimeData()->hasFormat(AssetLibraryPanel::mimeType())) return false;
    e->acceptProposedAction();
    const QString key = QString::fromUtf8(e->mimeData()->data(AssetLibraryPanel::mimeType()));
    const QPoint at = e->position().toPoint();
    for (ViewportWidget* vp : m_viewports) {
        if (!vp->isVisible()) continue;
        const QPoint local = vp->mapFrom(this, at);
        if (!vp->rect().contains(local)) continue;
        const auto spot = spotAt(m_doc, vp, local);
        if (!spot) {
            say(qtr("Nothing under the pointer to place %1 on.", key));
            return true;
        }
        const QJsonObject r = placeAssetAt(key, spot->point, spot->normal, spot->host, false);
        if (!r.value(QStringLiteral("ok")).toBool()) say(r.value(QStringLiteral("error")).toString());
        activateWindow();
        return true;
    }
    say(qtr("Drop an asset on a viewport to place it there."));
    return true;
}

// ---------------------------------------------------------------- MCP and the control channel

QJsonObject MainWindow::mcpAssetsRequest(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    const int limit = std::clamp(req.value(QStringLiteral("limit")).toInt(op == u"find" ? 10 : 200), 1, 1000);
    if (op == u"list" || op == u"find") {
        const as::Library lib = as::load(userFolder().toStdString(), &m_doc);
        const std::string text = op == u"find" ? req.value(QStringLiteral("query")).toString().toStdString() : std::string();
        if (op == u"find" && text.empty()) return fail(QStringLiteral("find: give query= (words in Chinese or English: \"窗\", \"tree\", \"wood bench\")."));
        const QString cat = req.value(QStringLiteral("category")).toString();
        const auto hits = as::search(lib, text, req.value(QStringLiteral("kind")).toString().toStdString(), req.value(QStringLiteral("source")).toString().toStdString());
        QJsonArray list;
        int total = 0;
        for (const as::Hit& h : hits) {
            if (!cat.isEmpty() && q(h.asset->category) != cat && q(h.asset->categoryZh) != cat) continue;
            ++total;
            if (list.size() >= limit) continue;
            QJsonObject o = assetJson(*h.asset, op == u"find");
            if (op == u"find") o["matched"] = q(h.why);
            list.append(o);
        }
        QJsonObject out{{"ok", true}, {"total", total}, {"assets", list}};
        if (op == u"list") {
            QJsonArray kinds;
            for (const as::KindInfo& k : as::kinds()) {
                int count = 0;
                for (const as::Asset& a : lib.assets) count += a.kind == k.id;
                QJsonObject ko{{"kind", q(k.id)}, {"name", q(k.name)}, {"name_zh", q(k.nameZh)}, {"count", count}};
                if (!k.waitsFor.empty()) ko["comes_with"] = q(k.waitsFor);
                kinds.append(ko);
            }
            out["kinds"] = kinds;
        }
        if (!lib.problems.empty()) {
            QJsonArray p;
            for (const auto& s : lib.problems) p.append(q(s));
            out["problems"] = p;
        }
        return out;
    }
    if (op == u"place") {
        const QString key = req.value(QStringLiteral("asset")).toString();
        if (key.isEmpty()) return fail(QStringLiteral("place: give asset= (a key from op=find, \"builtin:tree-round\", or its id)."));
        const as::Library lib = as::load(userFolder().toStdString(), &m_doc);
        const as::Asset* a = lib.find(key.toStdString());
        if (!a) return fail(QStringLiteral("No asset \"%1\" (op=find query=... finds them).").arg(key));
        if (a->kind == "node_group") return placeAssetAt(q(a->key()), ON_3dPoint::Origin, ON_3dVector::ZAxis, 0, true);
        const auto at = pointOf(req.value(QStringLiteral("at")));
        const dn::ObjectId on = dn::ObjectId(req.value(QStringLiteral("on")).toDouble());
        std::optional<as::Spot> spot;
        if (on) {
            if (!m_doc.find(on)) return fail(QStringLiteral("on: no object %1.").arg(on));
            ON_3dPoint p;
            if (at) p = *at;
            else {
                const ON_BoundingBox b = m_doc.find(on)->geometry->BoundingBox();
                p = ON_3dPoint(0.5 * (b.m_min.x + b.m_max.x), 0.5 * (b.m_min.y + b.m_max.y), b.m_max.z);
            }
            spot = as::spotOn(m_doc, on, p);
            if (!spot) return fail(QStringLiteral("on: object %1 has no faces to place on.").arg(on));
        } else {
            if (!at) return fail(QStringLiteral("place: give at=[x, y, z] (it is seated on the face below that point) or on=<object id> (its nearest face)."));
            spot = as::spotBelow(m_doc, *at);
        }
        return placeAssetAt(q(a->key()), spot->point, spot->normal, spot->host, true);
    }
    if (op == u"save") {
        as::SaveRequest r;
        r.kind = req.value(QStringLiteral("kind")).toString(QStringLiteral("object")).toStdString();
        r.name = req.value(QStringLiteral("name")).toString().toStdString();
        r.nameZh = req.value(QStringLiteral("name_zh")).toString().toStdString();
        r.category = req.value(QStringLiteral("category")).toString().toStdString();
        r.categoryZh = req.value(QStringLiteral("category_zh")).toString().toStdString();
        r.description = req.value(QStringLiteral("description")).toString().toStdString();
        r.descriptionZh = req.value(QStringLiteral("description_zh")).toString().toStdString();
        r.author = req.value(QStringLiteral("author")).toString(QStringLiteral("AI")).toStdString();
        for (const auto& t : req.value(QStringLiteral("tags")).toArray()) r.tags.push_back(t.toString().toStdString());
        const QString to = req.value(QStringLiteral("to")).toString(QStringLiteral("user"));
        if (to != u"user" && to != u"document") return fail(QStringLiteral("save: to=user (your library, every model) or to=document (this file)."));
        r.toDocument = to == u"document";
        const QJsonValue ids = req.value(QStringLiteral("ids"));
        if (ids.isArray())
            for (const auto& v : ids.toArray()) r.ids.push_back(dn::ObjectId(v.toDouble()));
        else if (ids.isUndefined() || ids.toString() == u"selected") r.ids = m_doc.selected();
        for (dn::ObjectId id : r.ids)
            if (!m_doc.find(id)) return fail(QStringLiteral("save: no object %1.").arg(id));
        if (r.kind == "node_group") {
            NodeEditorWindow* ed = nodeEditor(false);
            const auto node = dn::nodes::NodeId(req.value(QStringLiteral("node")).toDouble());
            if (!ed || !node) return fail(QStringLiteral("save kind=node_group: give node=<a subnet node's id in the node editor> (nodes op=list)."));
            std::string why;
            const auto sub = dn::nodes::assetFromSubnet(ed->graph(), node, &why);
            if (!sub) return fail(q(why));
            dn::nodes::SubnetAsset s = *sub;
            if (s.name.empty()) s.name = r.name;
            r.nodeText = dn::nodes::writeAssetFile(s);
        } else if (r.kind == "style") {
            const QString style = req.value(QStringLiteral("style")).toString();
            if (style.isEmpty()) return fail(QStringLiteral("save kind=style: give style=<a style's id> and library=form|arch."));
            r.payload = as::Json::object();
            r.payload.set("library", as::Json::string(req.value(QStringLiteral("library")).toString(QStringLiteral("form")).toStdString()));
            r.payload.set("style", as::Json::string(style.toStdString()));
        } else if (r.kind == "material" && req.value(QStringLiteral("colour")).isString()) {
            r.payload = as::Json::object();
            r.payload.set("colour", as::Json::string(req.value(QStringLiteral("colour")).toString().toStdString()));
            for (const char* f : {"metallic", "roughness", "opacity"})
                if (req.value(QLatin1String(f)).isDouble()) r.payload.set(f, as::Json::number(req.value(QLatin1String(f)).toDouble()));
        }
        std::string why;
        const auto saved = as::save(m_doc, r, userFolder().toStdString(), &why);
        if (!saved) return fail(q(why) + QStringLiteral("."));
        say(qtr("[AI] saved the asset %1 (%2).", q(saved->shownName(false)), q(saved->key())));
        if (m_assetPanel) m_assetPanel->refresh();
        if (m_materialsPanel) m_materialsPanel->reloadSaved();  // card THREE-MAT2: its Saved Materials
        QJsonObject out{{"ok", true}, {"asset", assetJson(*saved, true)}};
        out["said"] = QStringLiteral("Saved as %1; op=find or op=list finds it, op=place asset=%1 places it.").arg(q(saved->key()));
        return out;
    }
    if (op == u"rename" || op == u"remove") {  // card 77K: the user's own assets
        QString key = req.value(QStringLiteral("asset")).toString();
        if (key.startsWith(QStringLiteral("user:"))) key = key.mid(5);
        if (key.isEmpty() || key.contains(QLatin1Char(':')))
            return fail(QStringLiteral("%1: give asset=<one of your own assets' key, user:<id>> (op=list source=user lists them).").arg(op));
        std::string why;
        const bool ok = op == u"rename" ? as::renameUserAsset(userFolder().toStdString(), key.toStdString(),
                                                              req.value(QStringLiteral("name")).toString().toStdString(),
                                                              req.value(QStringLiteral("name_zh")).toString().toStdString(), &why)
                                        : as::removeUserAsset(userFolder().toStdString(), key.toStdString(), &why);
        if (!ok) return fail(QStringLiteral("%1: %2.").arg(op, q(why)));
        if (m_assetPanel) m_assetPanel->refresh();
        if (m_materialsPanel) m_materialsPanel->reloadSaved();  // card THREE-MAT2: its Saved Materials
        const QString said = op == u"rename" ? QStringLiteral("Renamed user:%1.").arg(key)
                                             : QStringLiteral("Took user:%1 out of the library (its files are in the assets folder's \"removed\" subfolder; "
                                                              "moving them back restores it).").arg(key);
        say((aiOrigin() ? QStringLiteral("[AI] ") : QString()) + said);
        return QJsonObject{{"ok", true}, {"said", said}};
    }
    return fail(QStringLiteral("assets takes op=list | find | place | save | rename | remove."));
}

QJsonObject MainWindow::assetsUiRequest(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("open"));
    if (op == u"open") {
        // Shown after this answer (a window shown while a request is answered answers it as "opened").
        showAssetLibrary(false);
        if (!m_assetWindow->isVisible()) {
            auto* later = new QTimer(this);
            later->setInterval(50);
            connect(later, &QTimer::timeout, this, [this, later, n = 0]() mutable {
                if (m_control && m_control->answering() && ++n < 200) return;
                later->stop();
                later->deleteLater();
                if (m_assetWindow) {
                    m_assetWindow->show();
                    m_assetWindow->raise();
                }
            });
            later->start();
        }
        if (req.contains(QStringLiteral("search"))) m_assetPanel->setSearch(req.value(QStringLiteral("search")).toString());
        if (req.contains(QStringLiteral("filter"))) m_assetPanel->setFilter(req.value(QStringLiteral("filter")).toString());
        if (req.contains(QStringLiteral("size"))) {
            const QJsonArray s = req.value(QStringLiteral("size")).toArray();
            if (s.size() == 2) m_assetWindow->resize(s[0].toInt(), s[1].toInt());
        }
        m_assetPanel->loadThumbnails();
        if (req.contains(QStringLiteral("about"))) m_assetPanel->showDescription(req.value(QStringLiteral("about")).toString());
        QJsonArray keys;
        for (const QString& k : m_assetPanel->shownKeys()) keys.append(k);
        return {{"ok", true}, {"shown", keys}, {"thumbnails", m_assetPanel->thumbnailsShown()}};
    }
    if (op == u"grab") {
        if (!m_assetWindow) return fail(QStringLiteral("The Asset Library is not open (op=open)."));
        const QString path = req.value(QStringLiteral("path")).toString();
        if (path.isEmpty()) return fail(QStringLiteral("grab: give path=."));
        return {{"ok", m_assetWindow->grab().save(path)}, {"path", path}};
    }
    if (op == u"drop") {
        // As a drop from the library at a pixel of the active viewport.
        ViewportWidget* vp = activeViewport();
        if (!vp) return fail(QStringLiteral("No viewport."));
        const QJsonArray px = req.value(QStringLiteral("pixel")).toArray();
        if (px.size() != 2) return fail(QStringLiteral("drop: give pixel=[x, y] in the active viewport."));
        const auto spot = spotAt(m_doc, vp, QPointF(px[0].toDouble(), px[1].toDouble()));
        if (!spot) return fail(QStringLiteral("Nothing under that pixel."));
        QJsonObject r = placeAssetAt(req.value(QStringLiteral("asset")).toString(), spot->point, spot->normal, spot->host, false);
        return r;
    }
    if (op == u"close") {
        if (m_assetWindow) m_assetWindow->hide();
        return {{"ok", true}};
    }
    return fail(QStringLiteral("assets_ui takes op=open | grab | drop | close."));
}
