// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-MAT2 (docs/commands/render_window.md, "卡 THREE-MAT2"): the Materials panel on a real document. Its
// swatches, a click giving the selection a material (one undo step), Apply to Layer, Remove Material, the controls
// writing the keys, a mixed selection. Called from the panel tests' main (tests/test_layers_panel.cpp).
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QImage>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QLabel>
#include <QSlider>
#include <QToolButton>
#include <cmath>
#include <cstdio>
#include <string>

#include "MaterialsPanel.h"
#include "core/Document.h"
#include "core/MaterialLibrary.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_materials_panel.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

std::string key(const dn::Document& doc, dn::ObjectId id, const std::string& k)
{
    if (const dn::Object* o = doc.find(id))
        for (const auto& [a, b] : o->userStrings)
            if (a == k) return b;
    return {};
}
}  // namespace

void materialsPanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    dn::Layer gl;
    gl.name = "Glass";
    const int glassLayer = doc.addLayer(gl);
    ON_3dPoint corners[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0), ON_3dPoint(0, 0, 10), ON_3dPoint(10, 0, 10), ON_3dPoint(10, 10, 10), ON_3dPoint(0, 10, 10)};
    ON_Brep* brep = ON_BrepBox(corners);
    const dn::ObjectId a = doc.add(*brep, 0), b = doc.add(*brep, 0), c = doc.add(*brep, glassLayer), d = doc.add(*brep, glassLayer);
    delete brep;
    CHECK(a && b && c && d);
    doc.setSelection({a});
    CHECK(doc.selected().size() == 1);
    doc.setSelection({});
    doc.setObjectColor(b, ON_Color(10, 200, 30));
    int edits = 0;
    QStringList said;
    MaterialsPanel::Hooks h;
    h.edit = [&](const QString& step, const std::function<void(dn::Document&)>& f) {
        doc.beginUndo(step.toStdString());
        f(doc);
        doc.endUndo();
        ++edits;
    };
    h.say = [&](const QString& s) { said << s; };
    h.autoName = [](const std::vector<dn::ObjectId>&) { return QStringLiteral("concrete"); };
    std::vector<MaterialsPanel::Saved> savedList;
    QString appliedKey;
    h.saved = [&] { return savedList; };
    h.applySaved = [&](const QString& key, const std::vector<dn::ObjectId>& ids) { appliedKey = key + ":" + QString::number(ids.size()); };
    MaterialsPanel panel(doc, h);

    // The swatches, by group (card THREE-MAT3: 108 in 12 folding groups, a search).
    CHECK(panel.swatchIds().size() == int(dn::matlib::presets().size()));
    CHECK(dn::matlib::presets().size() == 108);
    CHECK(panel.groupHeader(QStringLiteral("Glass")) && panel.groupHeader(QStringLiteral("Ground & landscape")));
    CHECK(panel.groupHeader(QStringLiteral("Glass"))->isChecked() && !panel.groupHeader(QStringLiteral("Wood"))->isChecked());
    CHECK(panel.visibleSwatchIds().contains(QStringLiteral("clear glass")) && !panel.visibleSwatchIds().contains(QStringLiteral("oak")));
    panel.groupHeader(QStringLiteral("Wood"))->click();  // opens it
    CHECK(panel.visibleSwatchIds().contains(QStringLiteral("oak")));
    panel.groupHeader(QStringLiteral("Wood"))->click();
    CHECK(!panel.visibleSwatchIds().contains(QStringLiteral("oak")));
    panel.filter(QStringLiteral("corten"));
    CHECK(panel.visibleSwatchIds() == QStringList{QStringLiteral("corten steel")});
    CHECK(panel.groupHeader(QStringLiteral("Glass"))->isHidden());
    panel.filter(QStringLiteral("brick"));
    CHECK(panel.visibleSwatchIds().size() >= 5 && panel.visibleSwatchIds().contains(QStringLiteral("dark brick")));
    panel.filter(QStringLiteral("zzz no such"));
    CHECK(panel.visibleSwatchIds().isEmpty());
    panel.filter(QString());
    CHECK(panel.visibleSwatchIds().contains(QStringLiteral("clear glass")) && !panel.visibleSwatchIds().contains(QStringLiteral("oak")));
    CHECK(!panel.groupHeader(QStringLiteral("Glass"))->isHidden());
    // Patterned balls: a brick ball differs from a plain one of its colour.
    const dn::matlib::Preset* redBrick = dn::matlib::preset("red brick");
    CHECK(MaterialsPanel::presetBall(*redBrick, 44, 1).toImage() !=
          MaterialsPanel::ball(QColor(QString::fromUtf8(redBrick->colour)), 0, redBrick->roughness, 0, false, 44, 1).toImage());
    CHECK(!MaterialsPanel::patternImage(QStringLiteral("mesh"), 64).isNull());
    CHECK(panel.swatch(QStringLiteral("brushed steel")) != nullptr);
    CHECK(panel.swatch(QStringLiteral("clear glass")) != nullptr);
    CHECK(!panel.swatch(QStringLiteral("brushed steel"))->icon().isNull());
    const QPixmap glassBall = MaterialsPanel::ball(QColor(Qt::white), 0, 0.02, 1, false, 44, 1);
    CHECK(glassBall.width() == 44);

    // Saved materials (the asset library's): read when asked, a swatch each, a click hands the key on.
    CHECK(!panel.swatch(QStringLiteral("saved:user:red")));
    savedList.push_back({QStringLiteral("user:red"), QStringLiteral("Red"), QStringLiteral("#cc2020"), 0, 0.4, 1});
    panel.reloadSaved();
    CHECK(panel.swatch(QStringLiteral("saved:user:red")) != nullptr);
    doc.setSelection({a, b});
    panel.swatch(QStringLiteral("saved:user:red"))->click();
    CHECK(appliedKey == QStringLiteral("user:red:2"));
    doc.setSelection({});

    // Nothing selected: the label says so, a click gives nothing.
    panel.refresh();
    CHECK(panel.currentLabel()->text().contains(QStringLiteral("nothing")));
    panel.swatch(QStringLiteral("copper"))->click();
    CHECK(edits == 0);
    CHECK(key(doc, a, "material.Name").empty());

    // No material yet: "Automatic: <what the page chose>".
    doc.setSelection({a, b});
    panel.refresh();
    CHECK(panel.currentLabel()->text().contains(QStringLiteral("Automatic: concrete")));

    // A click: both get copper, one undo step; the colour taken, the old one kept for Remove.
    panel.swatch(QStringLiteral("copper"))->click();
    CHECK(edits == 1);
    CHECK(key(doc, a, "material.Name") == "copper" && key(doc, b, "material.Name") == "copper");
    CHECK(key(doc, a, "material.Metallic") == "1");
    CHECK(key(doc, a, "material.Roughness") == "0.25");
    CHECK(key(doc, b, "material.PreviousColour") == "#0ac81e");
    CHECK(key(doc, a, "material.PreviousColour") == "layer");
    CHECK(doc.displayColor(*doc.find(a)) == dn::matlib::colourOf("#d48a62"));
    CHECK(panel.currentLabel()->text().contains(QStringLiteral("Copper")));
    CHECK(panel.slider(QStringLiteral("Metallic"))->value() == 100);
    CHECK(panel.slider(QStringLiteral("Roughness"))->value() == 25);
    doc.undo();
    CHECK(key(doc, a, "material.Name").empty() && key(doc, b, "material.Name").empty());
    CHECK(doc.displayColor(*doc.find(b)) == ON_Color(10, 200, 30));
    doc.redo();
    CHECK(key(doc, b, "material.Name") == "copper");

    // The controls write the keys (each move one step).
    panel.refresh();
    const int before = edits;
    panel.slider(QStringLiteral("Roughness"))->setValue(60);
    CHECK(edits == before + 1);
    CHECK(key(doc, a, "material.Roughness") == "0.6" && key(doc, b, "material.Roughness") == "0.6");
    panel.slider(QStringLiteral("Opacity"))->setValue(50);
    CHECK(key(doc, a, "material.Opacity") == "0.5");
    panel.setColour(QColor(200, 10, 10));
    CHECK(doc.displayColor(*doc.find(a)) == ON_Color(200, 10, 10));
    const auto got = dn::matlib::assigned(doc, *doc.find(b));
    CHECK(got && got->name == "copper" && std::abs(got->roughness - 0.6) < 1e-9 && std::abs(got->opacity - 0.5) < 1e-9);

    // A mixed selection.
    doc.setSelection({a});
    panel.swatch(QStringLiteral("glass"))->click();
    doc.setSelection({a, b});
    panel.refresh();
    CHECK(panel.currentLabel()->text().contains(QStringLiteral("mixed")));
    CHECK(dn::matlib::summary(doc, {a, b}) == "mixed");
    CHECK(dn::matlib::summary(doc, {c}) == "none");

    // Apply to Layer: the material last clicked to every object on the layer chosen.
    doc.setSelection({c});
    panel.refresh();
    CHECK(panel.layerBox()->currentData().toInt() == glassLayer);
    doc.setSelection({});
    panel.refresh();
    panel.swatch(QStringLiteral("tinted glass"))->click();  // nothing selected: only picked
    CHECK(panel.picked() == QStringLiteral("tinted glass"));
    const int stepsBefore = edits;
    panel.applyToLayer(panel.picked(), glassLayer);
    CHECK(edits == stepsBefore + 1);
    CHECK(key(doc, c, "material.Name") == "tinted glass" && key(doc, d, "material.Name") == "tinted glass");
    CHECK(key(doc, a, "material.Name") == "glass");

    // Remove Material: the keys gone, the colour back.
    doc.setSelection({b});
    panel.refresh();
    panel.removeMaterial();
    CHECK(key(doc, b, "material.Name").empty() && key(doc, b, "material.Roughness").empty() && key(doc, b, "material.PreviousColour").empty());
    CHECK(doc.displayColor(*doc.find(b)) == ON_Color(10, 200, 30));
    doc.undo();
    CHECK(key(doc, b, "material.Name") == "copper");

    // Card THREE-TEX: the texture controls. A brick image of our own (Qt-drawn) in a scratch folder as the 3dm's.
    const QString folder = QDir::tempPath() + QStringLiteral("/sf_panel_tex_%1").arg(QCoreApplication::applicationPid());
    QDir(folder).removeRecursively();
    QDir().mkpath(folder + QStringLiteral("/textures"));
    QImage bricks(64, 32, QImage::Format_RGB32);
    bricks.fill(QColor(170, 80, 50));
    {
        QPainter p(&bricks);
        p.setPen(QPen(QColor(230, 225, 215), 2));
        p.drawLine(0, 16, 64, 16);
        p.drawLine(32, 0, 32, 16);
        p.drawLine(0, 16, 0, 32);
    }
    const QString brickPath = folder + QStringLiteral("/textures/bricks.png");
    CHECK(bricks.save(brickPath));
    QString asked;
    h.pickImage = [&](const QString& title) { asked = title; return brickPath; };
    h.docFolder = [&] { return folder; };
    MaterialsPanel tex(doc, h);
    doc.setSelection({});
    tex.refresh();
    CHECK(tex.textureBox() && tex.textureBox()->isHidden());  // nothing selected: no image controls
    CHECK(tex.textureButton(QStringLiteral("Map")) && tex.textureButton(QStringLiteral("NormalMap")) && tex.textureButton(QStringLiteral("RoughnessMap")));
    doc.setSelection({c});
    tex.refresh();
    CHECK(!tex.textureBox()->isHidden());
    CHECK(!tex.tileWidth()->isEnabled() && !tex.clearTextureButton()->isEnabled());  // no image yet
    // The colour image: picked (one undo step), the keys, the name shown, the ball shows it.
    int texBefore = edits;
    tex.textureButton(QStringLiteral("Map"))->click();
    CHECK(edits == texBefore + 1);
    CHECK(!asked.isEmpty());
    CHECK(key(doc, c, "material.Map") == brickPath.toStdString());
    CHECK(key(doc, c, "material.MapRelative") == "textures/bricks.png");
    CHECK(doc.find(c)->color == ON_Color(255, 255, 255));
    CHECK(tex.textureLabel(QStringLiteral("Map"))->text() == QStringLiteral("bricks.png"));
    CHECK(tex.tileWidth()->isEnabled() && tex.clearTextureButton()->isEnabled());
    CHECK(tex.previewLabel()->isVisibleTo(&tex) && !tex.previewLabel()->pixmap().isNull());
    // The tile size and turn: typed values write the keys.
    tex.tileWidth()->setValue(0.24);
    tex.tileHeight()->setValue(0.12);
    tex.tileRotation()->setValue(90);
    CHECK(key(doc, c, "material.TileSize") == "0.24,0.12");
    CHECK(key(doc, c, "material.TileRotation") == "90");
    doc.setSelection({a});
    tex.refresh();
    CHECK(std::abs(tex.tileWidth()->value() - 1) < 1e-9);  // another object: its own (none)
    doc.setSelection({c});
    tex.refresh();
    CHECK(std::abs(tex.tileWidth()->value() - 0.24) < 1e-9 && std::abs(tex.tileHeight()->value() - 0.12) < 1e-9);
    // More Maps opens the normal and roughness rows.
    CHECK(tex.moreMapsBox()->isHidden());
    tex.moreMapsButton()->click();
    CHECK(!tex.moreMapsBox()->isHidden());
    tex.textureButton(QStringLiteral("RoughnessMap"))->click();
    CHECK(key(doc, c, "material.RoughnessMap") == brickPath.toStdString());
    // A missing file: kept, shown as missing.
    tex.setTexture(QStringLiteral("NormalMap"), folder + QStringLiteral("/gone.png"));
    CHECK(tex.textureLabel(QStringLiteral("NormalMap"))->text().contains(QStringLiteral("gone.png")));
    CHECK(tex.textureLabel(QStringLiteral("NormalMap"))->text() != QStringLiteral("gone.png"));
    CHECK(said.last().contains(QStringLiteral("gone.png")));
    // The textured ball differs from the plain one and has the image's colours.
    const QPixmap plain = MaterialsPanel::ball(QColor(Qt::white), 0, 0.8, 0, false, 44, 1);
    const QPixmap textured = MaterialsPanel::texturedBall(bricks, QColor(Qt::white), 0, 0.8, 44, 3, 1);
    CHECK(textured.size() == plain.size() && textured.toImage() != plain.toImage());
    const QColor mid = textured.toImage().pixelColor(22, 22);
    CHECK(mid.alpha() == 255);
    CHECK(textured.toImage().pixelColor(1, 1).alpha() == 0);  // outside the ball
    // A saved material with an image: a textured swatch.
    savedList.push_back({QStringLiteral("own/bricks"), QStringLiteral("Bricks"), QStringLiteral("#ffffff"), 0, 0.85, 1, brickPath, QString(), QString(), 0.24, 0.12, 0});
    tex.reloadSaved();
    CHECK(tex.swatch(QStringLiteral("saved:own/bricks")) != nullptr);
    // Clear Images: all of them gone, one undo step.
    texBefore = edits;
    tex.clearTextureButton()->click();
    CHECK(edits == texBefore + 1);
    CHECK(key(doc, c, "material.Map").empty() && key(doc, c, "material.RoughnessMap").empty() && key(doc, c, "material.NormalMap").empty());
    CHECK(tex.textureLabel(QStringLiteral("Map"))->text() != QStringLiteral("bricks.png"));
    doc.undo();
    CHECK(key(doc, c, "material.Map") == brickPath.toStdString());
    QDir(folder).removeRecursively();
}
