// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 67E (docs/commands/batch67_vehicles.md "67E"): the Vehicle window, built like the Architectural style and Jewelry
// windows. Everything in one place:
//   - left, the category (24, by family) and the form language (those that shape it); sliders for the main proportions
//     (a car's wheelbase, wheel, glass height, roof, overhangs and width; an aircraft's length, span and sweep; a boat's
//     length, beam and freeboard ...), each starting at the category's own value; the languages to compare, ticked
//     (up to 4, "plain" the category without one);
//   - right, the ticked ones side by side on the same category and values: each from the side and three-quarters from
//     the front (core/VehicleSheet.h's line drawing), with its criteria passed; built on a thread of the window's own,
//     the window answering all the while (a slider dragged builds again when it rests);
//   - under them, the picked one's checks: check vehicle_package (people, wheels, clearance, angles; wings and tail;
//     beam and freeboard) and check vehicle_surface (the reflections), and both sets of criteria;
//   - "Build in the model": one Vehicle line (Type=, Language=, the values in the model's units); the main window runs it.

#include <QImage>
#include <QWidget>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "core/Diagram.h"

class QComboBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QScrollArea;
class QSlider;
class QTimer;
class QVBoxLayout;
class QFormLayout;

class VehicleWindow : public QWidget {
    Q_OBJECT
public:
    struct Hooks {
        std::function<double()> unitsPerMetre;                 // the model's units a metre
        std::function<QString(const QString& line)> build;     // runs the Vehicle line; the message
    };
    VehicleWindow(QWidget* parent, Hooks hooks);
    ~VehicleWindow() override;

    // For tests and the control channel.
    bool setCategory(const std::string& id);
    std::string category() const { return m_category; }
    bool setLanguage(const std::string& id);  // "" or "none": plain
    std::string language() const { return m_language; }
    bool setValue(const std::string& field, double metres);  // a slider's field (wheelbase, wheel_d, glass, roof ...)
    std::vector<std::string> sliderFields() const;
    void setCompared(const std::vector<std::string>& languages);  // "" for plain
    std::vector<std::string> compared() const;
    QString commandLine() const;
    void buildCurrent();
    bool busy() const { return m_running; }
    int picturesShown() const;
    QString checksText() const;
    const QImage& board() const { return m_boardImage; }

protected:
    void showEvent(class QShowEvent* e) override;
    void resizeEvent(class QResizeEvent* e) override;

private:
    struct Result {
        dn::DiagramSheet side, threeQuarter;
        QString fit, checks, why;
        bool done = false;
    };
    void fillCategories();
    void categoryChanged();
    void fillLanguages();
    void fillSliders();
    void sliderMoved();
    void compareChanged(QListWidgetItem* item);
    void schedule();
    void startBuild();
    void finished(int generation, std::string key, Result r);
    void refreshBoard();
    std::string keyOf(const std::string& language) const;
    std::map<std::string, double> valuesNow() const;

    Hooks m_hooks;
    QComboBox* m_categoryBox = nullptr;
    QComboBox* m_languageBox = nullptr;
    QWidget* m_sliderBox = nullptr;
    QFormLayout* m_sliderForm = nullptr;
    QListWidget* m_compare = nullptr;
    QLabel* m_info = nullptr;
    QLabel* m_checks = nullptr;
    QLabel* m_picture = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_line = nullptr;
    QScrollArea* m_scroll = nullptr;
    QPushButton* m_buildButton = nullptr;
    QTimer* m_timer = nullptr;
    QImage m_boardImage;

    std::string m_category = "sedan", m_language;
    struct Slider {
        std::string field;
        double base = 0, lo = 0, hi = 0;
        QSlider* slider = nullptr;
        QLabel* value = nullptr;
    };
    std::vector<Slider> m_sliders;
    std::map<std::string, double> m_base;  // the category's numbers
    std::map<std::string, double> m_set;   // the sliders moved (metres)
    std::vector<std::string> m_compared;   // languages ticked ("" plain)
    std::map<std::string, Result> m_results;
    bool m_filling = false;
    std::thread m_thread;
    std::shared_ptr<std::atomic<bool>> m_cancel;
    bool m_running = false;
    int m_generation = 0;
};
