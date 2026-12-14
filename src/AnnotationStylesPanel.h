// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Annotation Styles panel (docs/commands/annotation_styles.md, Annotationstyles / EditAnnotationStyles): the
// document's styles with the current one ticked, and the chosen one's settings in groups (text, dimension numbers,
// arrows, dimension and extension lines, leaders, tolerance). A change is one undo step; the annotations using the
// style follow at once. The selected annotations' own settings can be put back to the style's.

#include <QWidget>

#include <functional>
#include <map>

#include "core/Document.h"

class QListWidget;
class QPushButton;
class QLabel;
class QFormLayout;
class QComboBox;
class QDoubleSpinBox;
class QSpinBox;
class QLineEdit;
class QCheckBox;
class QFontComboBox;

class AnnotationStylesPanel : public QWidget {
public:
    struct Hooks {
        std::function<void(const QString& line)> say;
        // ImportAnnotationStyles: a 3dm file asked for (empty: given up); tests answer directly.
        std::function<QString()> askFile;
        std::function<void(const QString& command, const QString& args)> run;
    };
    AnnotationStylesPanel(dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);
    void refresh();

    // For tests and the buttons: the rows (a tick before the current one), choosing one, and the settings by name
    // ("textHeight", "decimals", "arrow1" ... as the fields' object names) set as the user would.
    int rowCount() const;
    QString rowText(int row) const;
    void chooseRow(int row);
    int chosenRow() const;
    bool setField(const QString& name, const QVariant& value);
    QVariant field(const QString& name) const;
    void duplicateChosen();
    void deleteChosen();
    void makeChosenCurrent();
    void importStyles();
    // The selected annotations with settings of their own: how many, and put back to their styles' (one undo step).
    int ownSettingsCount() const;
    void resetSelected();

private:
    void build();
    void showChosen();  // the fields from the chosen style
    void apply(const std::function<void(ON_DimStyle&)>& change, const char* what);
    std::shared_ptr<const ON_DimStyle> chosen() const;
    dn::Document& m_doc;
    Hooks m_hooks;
    QListWidget* m_list = nullptr;
    QLabel* m_own = nullptr;
    QPushButton* m_reset = nullptr;
    QWidget* m_fields = nullptr;
    std::map<QString, QWidget*> m_byName;
    ON_UUID m_chosen = ON_nil_uuid;
    bool m_filling = false;  // the fields being set from the style: no change made
    std::vector<std::pair<ON_UUID, const void*>> m_shown;  // the list as shown (ids, and the styles: a change is a new one)
    ON_UUID m_shownCurrent = ON_nil_uuid;
};
