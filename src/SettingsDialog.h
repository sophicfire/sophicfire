// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Settings (DNURBS > Settings..., the Options command): DNURBS's own settings window. General > Language
// (docs/commands/languages.md); Modeling > Kernel (docs/commands/fillet_drag.md); General > open at start, Files
// (autosave, default folders), View (turning and zooming) and Alerts (AlerterSettings), from the document_settings card
// (docs/commands/document_settings.md). Every change takes effect at once and is saved; none is an undo step.

#include <QDialog>

#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTabWidget;

class SettingsDialog : public QDialog {
public:
    explicit SettingsDialog(QWidget* parent = nullptr);
    // Shows a page by its English name ("General", "Files", "View", "Modeling", "Modeling Aids", "Alerts"); false when
    // there is none.
    bool showPage(const QString& name);
    QString currentPage() const;
    // Modeling Aids' universal construction planes box changed: the window sets them (from its active viewport) and saves
    // the choice; and whether they are on now (both unset: the box does nothing, as in the panel tests).
    static std::function<void(bool)>& universalCPlanesChanged();
    static std::function<bool()>& universalCPlanesNow();
    static bool universalCPlanesOn();

private:
    void languageChosen();
    QWidget* folderRow(QLineEdit* edit, const QString& title);
    void filesChanged();
    void viewChanged();

    QTabWidget* m_tabs = nullptr;
    QComboBox* m_language = nullptr;
    QLabel* m_restart = nullptr;
    QComboBox* m_kernel = nullptr;
    QComboBox* m_openAtStart = nullptr;
    QCheckBox* m_autosave = nullptr;
    QSpinBox* m_autosaveMinutes = nullptr;
    QLineEdit* m_autosaveFolder = nullptr;
    QLineEdit* m_openFolder = nullptr;
    QLineEdit* m_saveFolder = nullptr;
    QLineEdit* m_templateFolder = nullptr;
    QDoubleSpinBox* m_rotateSpeed = nullptr;
    QDoubleSpinBox* m_zoomSpeed = nullptr;
    QCheckBox* m_reverseWheel = nullptr;
    QCheckBox* m_reversePan = nullptr;
    QCheckBox* m_universalCPlanes = nullptr;
    QCheckBox* m_smartTrack = nullptr;
};
