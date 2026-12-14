// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// DocumentProperties (File > Settings...; docs/commands/document_settings.md): this file's settings in one window, pages
// on the left: Units, Mesh (display mesh precision; MeshDocumentProperties opens it), Annotation, Linetypes (with the
// page linetype scale; DocumentPropertiesPageLinetypes opens it), Notes, Location. The fields edit a copy; OK hands it to
// the window, which changes the document in one undo step.

#include <QDialog>
#include <functional>

#include "core/DocSettings.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QRadioButton;
class QSpinBox;
class QStackedWidget;

class DocumentPropertiesDialog : public QDialog {
public:
    explicit DocumentPropertiesDialog(const dn::DocSettings& s, QWidget* parent = nullptr);
    // OK: the settings as the fields have them; return false to keep the window open (e.g. the units question cancelled).
    void setApplyHandler(std::function<bool(const dn::DocSettings&)> h) { m_apply = std::move(h); }
    dn::DocSettings settings() const;
    // Shows a page by its English name ("Units", "Mesh", "Annotation", "Linetypes", "Notes", "Location").
    bool showPage(const QString& name);
    QString currentPage() const;

    void accept() override;

private:
    void addPage(QWidget* page, const QString& title);
    void updateEnabled();
    void updateSample();

    dn::DocSettings m_original;
    std::function<bool(const dn::DocSettings&)> m_apply;
    QListWidget* m_list = nullptr;
    QStackedWidget* m_stack = nullptr;
    // Units
    QComboBox* m_units = nullptr;
    QDoubleSpinBox* m_absTol = nullptr;
    QDoubleSpinBox* m_angleTol = nullptr;
    QComboBox* m_distance = nullptr;
    QSpinBox* m_precision = nullptr;
    QLabel* m_sample = nullptr;
    // Mesh
    QRadioButton* m_coarse = nullptr;
    QRadioButton* m_smooth = nullptr;
    QRadioButton* m_custom = nullptr;
    QDoubleSpinBox* m_maxAngle = nullptr;
    QDoubleSpinBox* m_maxDeviation = nullptr;
    QDoubleSpinBox* m_maxEdge = nullptr;
    QDoubleSpinBox* m_minEdge = nullptr;
    // Annotation
    QCheckBox* m_modelScaling = nullptr;
    QCheckBox* m_layoutScaling = nullptr;
    // Linetypes
    QDoubleSpinBox* m_linetypeScale = nullptr;
    QDoubleSpinBox* m_pageLinetypeScale = nullptr;
    // Notes
    QPlainTextEdit* m_notes = nullptr;
    QCheckBox* m_notesOnOpen = nullptr;
    // Location
    QCheckBox* m_locationSet = nullptr;
    QDoubleSpinBox* m_latitude = nullptr;
    QDoubleSpinBox* m_longitude = nullptr;
    QDoubleSpinBox* m_elevation = nullptr;
    QDoubleSpinBox* m_north = nullptr;
};
