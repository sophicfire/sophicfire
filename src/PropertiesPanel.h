// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Properties panel (docs/commands/properties_panel.md): what the selected objects are, and their name, layer,
// display colour and linetype, changed here; every change one undo step.

#include <functional>
#include <memory>
#include <optional>

#include <QWidget>

#include "core/Document.h"
#include "GeneratorSliders.h"  // card GENSLIDER

namespace dn {
struct PatternPiece;
}

class QComboBox;

// Card 58F: "4 block instances", "1 curve": how many of a kind of object (its English word, as the Properties panel's
// Type row names it), in the interface's language.
QString kindCount(const char* kind, int n);
class QFormLayout;
class QGridLayout;
class QListWidget;
class QLabel;
class QLineEdit;
class QToolButton;

class PropertiesPanel : public QWidget {
public:
    PropertiesPanel(dn::Document& doc, std::function<void(const QString&)> say, QWidget* parent = nullptr);
    // Shows the selection again (call after every change of the model or the selection).
    void refresh();

    // What the panel's controls do (also for tests and scripts). Each applies to every selected object.
    void setName(const QString& name);
    void setLayer(int layer);
    void setColor(const ON_Color& color);  // ON_Color::UnsetColor: ByLayer
    void setLinetype(int linetype);        // -1: ByLayer
    // Print width (mm; 0: ByLayer, below 0: no print) and print colour (UnsetColor: ByLayer) (docs/commands/files_print.md).
    void setPrintWidth(double mm);
    void setPrintColor(const ON_Color& color);
    QComboBox* printWidthBox() const { return m_printWidth; }
    // Batch 20, render_leftovers card: the selected surfaces' own display mesh precision (none: the file's).
    void setMeshPrecision(const std::optional<dn::DisplayPrecision>& p);
    QComboBox* meshBox() const { return m_mesh; }
    QString typeText() const;
    QString geometryText() const;
    QLineEdit* nameField() const { return m_name; }
    QComboBox* layerBox() const { return m_layer; }
    QToolButton* colorButton() const { return m_color; }
    QToolButton* linetypeButton() const { return m_linetype; }
    // Batch 18, jewelry card (docs/commands/jewelry.md): one gem selected: its cut, size and proportions, typed over to
    // make it again in place ("Round 5 x 5 mm, table 56%, ..." or "Cut=Oval Size=6"). False (said) when not understood.
    bool setGem(const QString& words);
    QLineEdit* gemField() const { return m_gem; }

    // ---- card 62A (docs/commands/batch62_live_modeling.md): where one selected object came from (other objects: the
    // command and the objects it was made from, History), and under it its own modifier stack (core/Modifiers.h): a row
    // a layer with an eye (on / off), dragged to reorder; Add, Remove, Collapse and Edit base; the chosen layer's values
    // below (a slider shows the change live and coarse, letting go makes it one undo step, fine). Every change one undo step.
    void showModifiers();  // scrolled to the modifier list
    QLabel* fromLabel() const { return m_from; }
    QListWidget* modifierList() const { return m_mods; }
    QWidget* modifierValues() const { return m_paramBox; }
    int currentModifier() const;
    void chooseModifier(int layer);
    bool addModifier(int kind);  // a dn::ModKind
    bool toggleModifier(int layer);
    bool moveModifier(int from, int to);
    bool removeModifier(int layer);
    bool collapseModifiers(int upTo);  // -1: the whole stack
    bool setEditingBase(bool on);
    bool setModifierValue(int layer, const QString& name, const QString& value);
    // A number dragged: shown at once, coarse, nothing recorded; `release`: let go, worked out fine as one undo step.
    bool dragModifierValue(int layer, const QString& name, double value, bool release);
    // Card MOD-EDGES: a parameter that names edges or faces (Fillet's and Chamfer's Edges, Shell's Open) has a Pick...
    // button; it asks the window to pick them in the view on the layer's input (the ModifierParts command). The picker gets
    // the object, the layer's id and the parameter's name; true when the pick started.
    using PartsPicker = std::function<bool(dn::ObjectId, const QString& layer, const QString& param)>;
    void setPartsPicker(PartsPicker f) { m_partsPicker = std::move(f); }
    bool pickModifierParts(int layer, const QString& name);

    // ---- card CODEGEN (docs/commands/code_generators.md, core/Generators.h): one selected object a code generator made: the
    // generator's name and its parameters; a value changed runs it again ("RunGenerator Id=<id> <name>=<value>", one undo
    // step, the objects keeping their ids) through `runLine` (the window's runner). Card GENSLIDER: the same controls as the
    // Generator Sliders panel (GeneratorSliders.h): sliders with number boxes, switches, point boxes, lines.
    using LineRunner = std::function<bool(const QString& line)>;
    void setGeneratorRunner(LineRunner f);
    void setGeneratorHooks(const GeneratorSliders::Hooks& h);
    QWidget* generatorBox() const { return m_genBox; }
    GeneratorSliders* generatorSliders() const { return m_genSliders; }
    bool setGeneratorValue(const QString& name, const QString& value);

    // ---- card 63A (docs/commands/batch63_pattern_cloth.md, core/Pattern.h): one pattern piece selected (or its 3D
    // placement): its name, type (cloth / rigid), shrink or grow, up or down force, colour, thickness and grain line, and
    // its segments and seams (with their lengths; a seam whose sides differ is marked). Every change one undo step.
    QWidget* patternBox() const { return m_patternBox; }
    QString patternText() const;  // the segments and seams as the panel lists them
    bool setPieceName(const QString& name);
    bool setPieceKind(bool rigid);
    bool setPieceShrink(double v);
    bool setPieceForce(double v);
    bool setPieceThickness(double v);
    bool setPieceColor(const ON_Color& c);
    bool setPieceGrain(std::optional<double> degrees);  // none: along the long side

private:
    void edit(const std::function<void()>& change);
    std::vector<const dn::Object*> selection() const;
    void chooseColor();
    void chooseLinetype();
    void refreshModifiers();  // card 62A
    void rebuildModifierValues();
    const dn::Object* stackObject() const;  // the one selected object
    void refreshPattern();                    // card 63A
    const dn::Object* patternObject() const;  // the one selected piece (or the piece of the one selected placement)
    bool changePiece(const std::function<void(dn::PatternPiece&)>& f);
    bool changeStack(const QString& step, const std::function<bool(dn::ObjectId)>& f);

    dn::Document& m_doc;
    std::function<void(const QString&)> m_say;
    bool m_building = false;
    QLabel* m_type = nullptr;
    QLineEdit* m_name = nullptr;
    QComboBox* m_layer = nullptr;
    QToolButton* m_color = nullptr;
    QToolButton* m_linetype = nullptr;
    QComboBox* m_printWidth = nullptr;   // files_print card
    QToolButton* m_printColor = nullptr;
    QComboBox* m_mesh = nullptr;  // render_leftovers card
    QLabel* m_geometry = nullptr;
    QLineEdit* m_gem = nullptr;  // jewelry card
    QFormLayout* m_form = nullptr;
    // Card 62A.
    QLabel* m_from = nullptr;
    QWidget* m_modBox = nullptr;
    QListWidget* m_mods = nullptr;
    QToolButton* m_modAdd = nullptr;
    QToolButton* m_modRemove = nullptr;
    QToolButton* m_modCollapse = nullptr;
    QToolButton* m_modBase = nullptr;
    QWidget* m_paramBox = nullptr;
    QGridLayout* m_params = nullptr;
    std::string m_layerId;  // the chosen layer's id, kept across refreshes
    bool m_dragging = false;
    dn::ObjectId m_dragId = 0;
    int m_dragLayer = -1;
    std::shared_ptr<const dn::ModifierStack> m_dragStart;
    std::shared_ptr<dn::ModifierStack> m_dragWork;
    std::shared_ptr<const ON_Geometry> m_dragGeometry;
    PartsPicker m_partsPicker;  // card MOD-EDGES
    // Card CODEGEN.
    QWidget* m_genBox = nullptr;
    QLabel* m_genTitle = nullptr;
    GeneratorSliders* m_genSliders = nullptr;  // card GENSLIDER
    void refreshGenerator();
    // Card 63A.
    QWidget* m_patternBox = nullptr;
    QLineEdit* m_pieceName = nullptr;
    QComboBox* m_pieceKind = nullptr;
    class QDoubleSpinBox* m_pieceShrink = nullptr;
    class QDoubleSpinBox* m_pieceForce = nullptr;
    class QDoubleSpinBox* m_pieceThickness = nullptr;
    QToolButton* m_pieceColor = nullptr;
    QLineEdit* m_pieceGrain = nullptr;
    QLabel* m_pieceParts = nullptr;
};
