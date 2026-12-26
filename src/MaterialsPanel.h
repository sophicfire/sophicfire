// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card THREE-MAT2 (docs/commands/render_window.md, "卡 THREE-MAT2"): the Materials panel, a page of the right-hand
// panels. The library: the render window's 25 ready materials in groups, each a ball drawn from its colour, roughness,
// metal and glass, and the Asset Library's saved materials under Saved. A click gives the selected objects that material
// (one undo step); Apply to Layer gives it to every object on a layer; Remove Material takes it away (the render window
// chooses again). Below, the selection's material: its name ("mixed", "Automatic: ..." when the render window can tell),
// and for objects that have one its colour, roughness, metallic and opacity. Stored as the objects' user text
// (core/MaterialLibrary.h), so it is saved in the file, undone, exported to glTF / USD and read by the render window.
// The panel reads the document and works through hooks; it knows nothing of the window.
// Card THREE-TEX: the user's own images on the selection's material (Texture... for the colour image, More Maps for a
// normal and a roughness image), the size in metres one image covers and its turn, Clear; the ball shows the image.

#include <QWidget>

#include <functional>
#include <string>
#include <vector>

#include <cstdint>

class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QGridLayout;
class QLabel;
class QPushButton;
class QSlider;
class QToolButton;
class QVBoxLayout;

namespace dn {
class Document;
namespace matlib {
struct Preset;
}
using ObjectId = std::uint64_t;
}  // namespace dn

class MaterialsPanel : public QWidget {
    Q_OBJECT
public:
    // A saved material (the Asset Library's kind "material").
    struct Saved {
        QString key, name;
        QString colour;  // #rrggbb
        double metallic = 0, roughness = 0.5, opacity = 1;
        QString map, normalMap, roughnessMap;  // card THREE-TEX: the images' paths (empty: none)
        double tileW = 1, tileH = 1, tileRotation = 0;
    };
    struct Hooks {
        // Runs an edit as one undo step named `step` (a running command is ended first); the window redraws.
        std::function<void(const QString& step, const std::function<void(dn::Document&)>& edit)> edit;
        std::function<void(const QString&)> say;
        // What the render window chose for these objects ("glass", "concrete" ...; empty: it is not open or can't tell).
        std::function<QString(const std::vector<dn::ObjectId>&)> autoName;
        // The saved materials; one given to objects (by its key); the selection's material saved as one (its name).
        std::function<std::vector<Saved>()> saved;
        std::function<void(const QString& key, const std::vector<dn::ObjectId>& ids)> applySaved;
        std::function<void(const QString& name)> saveSelection;
        // Asks for a name (empty: cancelled).
        std::function<QString(const QString& title, const QString& label)> askName;
        // Card THREE-TEX: asks for an image file (empty: cancelled); the 3dm's folder (empty: not saved).
        std::function<QString(const QString& title)> pickImage;
        std::function<QString()> docFolder;
    };
    MaterialsPanel(const dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);
    // Reads the document again (after every change; cheap when nothing it shows changed).
    void refresh();
    // Shows the selection's part again (the render window's answer came).
    void showAgain() { m_shownKey.clear(); refresh(); }
    // The saved materials read again (the asset library is read only then: when the panel is shown, after saving).
    void reloadSaved();

    // Tests: the swatches (preset id or "saved:<key>" -> button), a click on one, the controls.
    QToolButton* swatch(const QString& id) const;
    QStringList swatchIds() const;
    void applyPreset(const QString& id);
    void applyToLayer(const QString& id, int layer);
    void removeMaterial();
    QLabel* currentLabel() const { return m_current; }
    QComboBox* layerBox() const { return m_layer; }
    QSlider* slider(const QString& key) const;  // "Roughness", "Metallic", "Opacity"
    void setColour(const QColor& c);
    QString picked() const { return m_picked; }  // the swatch last clicked (Apply to Layer uses it)
    // Card THREE-TEX: an image on the selection ("Map", "NormalMap", "RoughnessMap"; an empty path takes it away), the
    // tile and its turn; the controls (tests).
    void setTexture(const QString& kind, const QString& path);
    void chooseTexture(const QString& kind);
    void setTile(double w, double h);
    void setTileRotation(double degrees);
    QWidget* textureBox() const { return m_texBox; }
    QPushButton* textureButton(const QString& kind) const;  // "Map", "NormalMap", "RoughnessMap"
    QPushButton* clearTextureButton() const { return m_clearTex; }
    QLabel* textureLabel(const QString& kind) const;
    QDoubleSpinBox* tileWidth() const { return m_tileW; }
    QDoubleSpinBox* tileHeight() const { return m_tileH; }
    QDoubleSpinBox* tileRotation() const { return m_tileRot; }
    QToolButton* moreMapsButton() const { return m_moreMaps; }
    QWidget* moreMapsBox() const { return m_moreBox; }
    QLabel* previewLabel() const { return m_preview; }
    // Card THREE-MAT3: the search box and the folding groups (tests): the balls a search shows, a group's heading.
    QLineEdit* searchBox() const { return m_search; }
    void filter(const QString& text);
    QStringList visibleSwatchIds() const;
    QToolButton* groupHeader(const QString& group) const;  // "Glass", "Metal" ... (English)
    // A ready material's ball: its pattern at real size where it has one (brick, tiles, boards, speckle ...).
    static QPixmap presetBall(const dn::matlib::Preset& p, int size, qreal dpr = 2.0);
    static QImage patternImage(const QString& kind, int size);

    // The swatch picture (also the Asset Library's look of a material): a shaded ball.
    static QPixmap ball(const QColor& colour, double metallic, double roughness, double transmission, bool emissive, int size,
                        qreal dpr = 2.0);
    // Card THREE-TEX: a ball with an image on it (the image wrapped round it, tinted by `tint`, then shaded); `tilesAcross`
    // images across the ball. A null image: the plain ball.
    static QPixmap texturedBall(const QImage& image, const QColor& tint, double metallic, double roughness, int size, double tilesAcross = 2,
                                qreal dpr = 2.0);

private:
    void build();
    void fillSaved();
    void showSelection();
    void addSwatch(QGridLayout* grid, int index, const QString& id, const QString& name, const QPixmap& pm);
    void addSwatch(QGridLayout* grid, int index, const QString& id, const QString& name, const QIcon& icon);
    void sliderMoved(const QString& key, int value);
    void pickColour();
    std::vector<dn::ObjectId> selection() const;
    void buildTextures(class QVBoxLayout* outer);
    void showGroups();
    struct Group {
        QString name;
        QToolButton* head = nullptr;
        QWidget* body = nullptr;
        QGridLayout* grid = nullptr;
        QStringList ids;
    };
    std::vector<Group> m_groups;
    QLineEdit* m_search = nullptr;
    void showTextures(const std::vector<dn::ObjectId>& ids);

    const dn::Document& m_doc;
    Hooks m_h;
    QVBoxLayout* m_lib = nullptr;
    QWidget* m_savedBox = nullptr;
    QGridLayout* m_savedGrid = nullptr;
    QLabel* m_current = nullptr;
    QLabel* m_hint = nullptr;
    QComboBox* m_layer = nullptr;
    QPushButton* m_toLayer = nullptr;
    QPushButton* m_remove = nullptr;
    QPushButton* m_save = nullptr;
    QToolButton* m_colour = nullptr;
    QWidget* m_controls = nullptr;
    QWidget* m_texBox = nullptr;
    QWidget* m_moreBox = nullptr;
    QToolButton* m_moreMaps = nullptr;
    QPushButton* m_clearTex = nullptr;
    QDoubleSpinBox* m_tileW = nullptr;
    QDoubleSpinBox* m_tileH = nullptr;
    QDoubleSpinBox* m_tileRot = nullptr;
    QLabel* m_preview = nullptr;
    std::vector<std::pair<QString, QPushButton*>> m_texButtons;
    std::vector<std::pair<QString, QLabel*>> m_texLabels;
    std::vector<std::pair<QString, QSlider*>> m_sliders;
    std::vector<std::pair<QString, QLabel*>> m_values;
    std::vector<std::pair<QString, QToolButton*>> m_swatches;
    QString m_picked;
    std::string m_shownKey;
    std::string m_savedKey;
    bool m_filling = false;
};
