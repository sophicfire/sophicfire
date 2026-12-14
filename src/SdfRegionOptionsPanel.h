// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card SDFR-2 (docs/commands/batch54_plan.md, "SDFR-2 完成"): SDFRegion's options as controls, shown in the SDF panel
// while SDFRegion runs: Op as three buttons with icons (Union, Subtract, Intersect), Blend as a slider with a number box,
// Mode as three buttons (Auto, Displace, Replace), MaxDepth and Resolution as number boxes, a line saying what the preview
// did, and Apply / Cancel.
//
// Self-contained on purpose: it knows nothing of the window, the SDF panel or the command. It types the options into the
// running command (`type`, "Blend=2"; "~Blend=2" while the slider moves) and reads them back from the command's prompt
// (refresh), so it and the command line always agree. Card DCUT-3 builds a reusable "command options panel" in parallel;
// this widget can move onto it as it is (its options are the prompt's OptionState list).

#include <QWidget>

#include <functional>
#include <map>
#include <vector>

#include "core/Command.h"

class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QToolButton;

class SdfRegionOptionsPanel : public QWidget {
public:
    // type: text given to the running command ("Op=Subtract", "~Blend=2"); apply: Enter; cancel: Escape.
    SdfRegionOptionsPanel(std::function<void(const QString&)> type, std::function<void()> apply, std::function<void()> cancel,
                          QWidget* parent = nullptr);
    // The values as the command's prompt shows them (a prompt without them, e.g. a value being asked, leaves them).
    void refresh(const std::vector<dn::OptionState>& options);
    // What the preview says ("Preview (coarse, 0.21 s): Replace ...") and what is being picked.
    void setStatus(const QString& text);

    // For the tests.
    QToolButton* opButton(const QString& op) const;
    QToolButton* modeButton(const QString& mode) const;
    QSlider* blendSlider() const { return m_blendSlider; }
    QDoubleSpinBox* blendBox() const { return m_blendBox; }
    QDoubleSpinBox* maxDepthBox() const { return m_maxDepth; }
    QSpinBox* resolutionBox() const { return m_resolution; }
    QPushButton* applyButton() const { return m_apply; }
    QPushButton* cancelButton() const { return m_cancel; }
    QLabel* statusLabel() const { return m_status; }
    double blendRange() const { return m_blendRange; }

private:
    void setBlendSlider(double v);
    double blendFromSlider() const;

    std::function<void(const QString&)> m_type;
    std::map<QString, QToolButton*> m_ops, m_modes;
    QSlider* m_blendSlider = nullptr;
    QDoubleSpinBox* m_blendBox = nullptr;
    QDoubleSpinBox* m_maxDepth = nullptr;
    QSpinBox* m_resolution = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_apply = nullptr;
    QPushButton* m_cancel = nullptr;
    double m_blendRange = 20;  // the slider's whole range (grows with the value typed)
};
