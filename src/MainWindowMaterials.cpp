// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-MAT2 (docs/commands/render_window.md, "卡 THREE-MAT2"): the window's side of the Materials panel
// (MaterialsPanel.h): its page in the right-hand panels, its strip button, Window > Panels > Materials, the saved
// material assets (the Asset Library's kind "material") and what the render window chose for the selection.
#include <QActionGroup>
#include <QDir>
#include <QFileDialog>
#include <QInputDialog>
#include <QMenu>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QToolBar>

#include "Language.h"
#include "MainWindow.h"
#include "MaterialsPanel.h"
#include "PlaceholderIcon.h"
#include "RenderWindow.h"
#include "ViewportWidget.h"
#include "core/Assets.h"
#include "core/MaterialLibrary.h"

namespace as = dn::assets;
namespace ml = dn::matlib;

namespace {

QString assetFolder()
{
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    const QString base = !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(base).filePath(QStringLiteral("assets"));
}

}  // namespace

void MainWindow::materialsEdit(const QString& step, const std::function<void(dn::Document&)>& f)
{
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    m_doc.beginUndo(step.toStdString());
    f(m_doc);
    m_doc.endUndo();
    for (auto* v : m_viewports) v->update();
}

void MainWindow::addMaterialsPanel(QStackedWidget* stack, QToolBar* strip, QActionGroup* group)
{
    MaterialsPanel::Hooks h;
    h.edit = [this](const QString& step, const std::function<void(dn::Document&)>& f) { materialsEdit(step, f); };
    h.say = [this](const QString& s) { say(s); };
    // What the render window chose: asked without waiting; the answer shows when it comes.
    h.autoName = [this](const std::vector<dn::ObjectId>& ids) -> QString {
        if (!m_renderWindow || !m_renderWindow->pageReady()) return {};
        if (ids == m_materialsChosenIds) return m_materialsChosen;
        m_materialsChosenIds = ids;
        m_materialsChosen.clear();
        QPointer<MainWindow> self(this);
        m_renderWindow->chosenFor(ids, [self, ids](const QStringList& chosen) {
            if (!self || self->m_materialsChosenIds != ids) return;
            QStringList shown;
            for (const QString& c : chosen) {
                const ml::Preset* p = ml::preset(c.toStdString());
                shown << (p ? qtr(p->name) : qtr(c));  // "its colour", "metal": in the translations too
            }
            self->m_materialsChosen = shown.join(QStringLiteral(", "));
            if (self->m_materialsPanel) self->m_materialsPanel->showAgain();
        });
        return {};
    };
    h.saved = [this] {
        std::vector<MaterialsPanel::Saved> out;
        const as::Library lib = as::load(assetFolder().toStdString(), &m_doc);
        const bool zh = dn::currentLanguage().startsWith(QLatin1String("zh"));
        for (const as::Asset& a : lib.assets) {
            if (a.kind != "material") continue;
            MaterialsPanel::Saved s;
            s.key = QString::fromStdString(a.key());
            s.name = QString::fromStdString(a.shownName(zh));
            s.colour = QString::fromStdString(a.payload.str("colour", "#a0a0a0"));
            s.metallic = a.payload.num("metallic", 0);
            s.roughness = a.payload.num("roughness", 0.5);
            s.opacity = a.payload.num("opacity", 1);
            // Card THREE-TEX: the images' paths (a saved material keeps the paths, not the images).
            s.map = QString::fromStdString(a.payload.str("map"));
            s.normalMap = QString::fromStdString(a.payload.str("normalMap"));
            s.roughnessMap = QString::fromStdString(a.payload.str("roughnessMap"));
            s.tileW = a.payload.num("tileWidth", 1);
            s.tileH = a.payload.num("tileHeight", 1);
            s.tileRotation = a.payload.num("tileRotation", 0);
            out.push_back(s);
        }
        return out;
    };
    // A saved material: the preset it was saved from (or the nearest one) with its own colour and values.
    h.applySaved = [this](const QString& key, const std::vector<dn::ObjectId>& ids) {
        const as::Library lib = as::load(assetFolder().toStdString(), &m_doc);
        const as::Asset* a = lib.find(key.toStdString());
        if (!a || a->kind != "material") return say(qtr("There is no saved material %1.", key));
        const double metallic = a->payload.num("metallic", 0), roughness = a->payload.num("roughness", 0.5), opacity = a->payload.num("opacity", 1);
        std::string preset = a->payload.str("preset");
        if (!ml::preset(preset)) preset = ml::nearestPreset(metallic, roughness, opacity);
        const QString name = QString::fromStdString(a->shownName(dn::currentLanguage().startsWith(QLatin1String("zh"))));
        materialsEdit(qtr("Material %1", name), [&](dn::Document& d) {
            ml::assignValues(d, ids, preset, ml::colourOf(a->payload.str("colour", "#a0a0a0")), metallic, roughness, opacity);
            // Card THREE-TEX: its images (the colour stays as saved: it tints the image).
            const std::string folder = documentFolder().toStdString();
            bool any = false;
            for (const auto& [field, kind] : {std::pair<const char*, const char*>{"map", "Map"}, {"normalMap", "NormalMap"}, {"roughnessMap", "RoughnessMap"}}) {
                const std::string path = a->payload.str(field);
                ml::setTexture(d, ids, kind, path, folder);
                any = any || !path.empty();
            }
            if (any) {
                for (auto id : ids) d.setObjectColor(id, ml::colourOf(a->payload.str("colour", "#ffffff")));
                ml::setTile(d, ids, a->payload.num("tileWidth", 1), a->payload.num("tileHeight", 1));
                ml::setTileRotation(d, ids, a->payload.num("tileRotation", 0));
            }
        });
        say(qtr("%1 object(s) get %2.", int(ids.size()), name));
    };
    h.saveSelection = [this](const QString& name) {
        const auto sel = m_doc.selected();
        const dn::Object* o = sel.empty() ? nullptr : m_doc.find(sel.front());
        const auto mat = o ? ml::assigned(m_doc, *o) : std::nullopt;
        if (!mat) return say(qtr("Select an object that has a material first."));
        as::SaveRequest r;
        r.kind = "material";
        r.name = name.toStdString();
        r.category = "Materials";
        r.categoryZh = "材质";  // i18n: as is (the record's own Chinese category)
        r.ids = {o->id};
        r.payload = as::Json::object();
        r.payload.set("colour", as::Json::string(ml::hexOf(mat->colour)));
        r.payload.set("metallic", as::Json::number(mat->metallic));
        r.payload.set("roughness", as::Json::number(mat->roughness));
        r.payload.set("opacity", as::Json::number(mat->opacity));
        if (ml::preset(mat->name)) r.payload.set("preset", as::Json::string(mat->name));
        // Card THREE-TEX: the images by path (absolute, as stored), the tile and its turn.
        const ml::Textures t = ml::textures(*o);
        if (t.any()) {
            if (!t.map.empty()) r.payload.set("map", as::Json::string(t.map));
            if (!t.normalMap.empty()) r.payload.set("normalMap", as::Json::string(t.normalMap));
            if (!t.roughnessMap.empty()) r.payload.set("roughnessMap", as::Json::string(t.roughnessMap));
            r.payload.set("tileWidth", as::Json::number(t.tileW));
            r.payload.set("tileHeight", as::Json::number(t.tileH));
            r.payload.set("tileRotation", as::Json::number(t.rotation));
        }
        std::string why;
        const auto saved = as::save(m_doc, r, assetFolder().toStdString(), &why);
        if (!saved) return say(qtr("Not saved as an asset: %1", QString::fromStdString(why)));
        say(qtr("Saved as the asset %1 (%2).", QString::fromStdString(saved->shownName(false)), QString::fromStdString(saved->key())));
        if (m_materialsPanel) m_materialsPanel->reloadSaved();
    };
    h.askName = [this](const QString& title, const QString& label) { return QInputDialog::getText(this, title, label); };
    h.pickImage = [this](const QString& title) {
        const QString start = documentFolder().isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) : documentFolder();
        return QFileDialog::getOpenFileName(this, title, start, qtr("Images (*.png *.jpg *.jpeg *.webp)"));
    };
    h.docFolder = [this] { return documentFolder(); };
    m_materialsPanel = new MaterialsPanel(m_doc, h, stack);
    stack->addWidget(m_materialsPanel);
    const QString art = QStringLiteral("panel.materials");
    QAction* a = strip->addAction(PlaceholderIcon::hasArtwork(art) ? PlaceholderIcon::forCommand(art, QStringLiteral("Materials"), true)
                                                                   : PlaceholderIcon::make(QStringLiteral("Materials"), false),
                                  qtrAs("render materials", "Materials"));
    a->setToolTip(qtr("Materials: give the selected objects a material for the render window and export"));
    a->setCheckable(true);
    a->setObjectName(QStringLiteral("panelMaterials"));
    group->addAction(a);
    m_materialsPanelAction = a;
    connect(a, &QAction::triggered, this, [this] { showMaterialsPanel(); });
}

void MainWindow::addMaterialsMenu()
{
    QMenu* panels = m_menus.value(QStringLiteral("menu.window_panels"));
    if (!panels) return;
    QAction* a = panels->addAction(qtrAs("render materials", "Materials"), this, [this] { showMaterialsPanel(); });
    a->setMenuRole(QAction::NoRole);
    a->setToolTip(qtr("Materials: give the selected objects a material for the render window and export"));
}

void MainWindow::showMaterialsPanel()
{
    if (!m_panels || !m_materialsPanel) return;
    if (m_balloonPanel && m_panels->currentWidget() == m_balloonPanel) m_balloonPanelPinned = false;
    m_panels->setCurrentWidget(m_materialsPanel);
    if (m_materialsPanelAction) m_materialsPanelAction->setChecked(true);
    m_materialsPanel->reloadSaved();
    m_materialsPanel->refresh();
}

void MainWindow::materialsDocChanged()
{
    if (m_materialsPanel && m_panels && m_panels->currentWidget() == m_materialsPanel) m_materialsPanel->refresh();
}
