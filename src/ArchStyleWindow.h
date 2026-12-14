// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Architectural style window (the user, 2026-11-29: the card opened a diagram window showing four styles, its Style
// list was the drawing's, and a style could only be chosen on the command line). Everything in one place:
//   - left, every style (the library's 222 and the user's and the document's own), grouped as styles and movements,
//     architects (under the movement they belong to) and own styles, searched in either language by name, architect,
//     period, region or keyword;
//   - right, the ticked styles (at most 8) side by side;
//   - "Build in the model": the style the row picked on the left names, as ArchStyle Style= does on the masses.
// Card 65A (docs/commands/batch65_arch_style_quality.md "65A"): browsing builds nothing. Each library style shows its
// ready-made picture at once (data/arch_styles/previews: the style on the slab test mass, simple detail; 8 in well under
// a second); only the picked style is built, when asked ("Preview on my masses"), on a thread of its own with progress
// and Cancel, the window answering all the while. Its result replaces that style's picture, marked as made on your
// masses. The window only shows; the main window gives the masses and builds (Hooks).
// Card 65C: "Mass: Keep / Regroup by style" (ArchStyle Typology=): Keep (the default) builds on the masses as they are and
// the window says when they do not suit the picked style's type (a siheyuan is one storey round a court ...); Regroup
// lays their footprints out by the type first, in the preview and in the model.
// Card 65F: the picked style tuned: Mix (a second style and a weight slider), Work (the picked style's representative
// works: one lays its own parameters and moves over the style), Strength (0-100 %: core/arch/ArchStrength.h), and Save as
// my style (the composed style kept in the user's styles). Tuning builds nothing: the board keeps the ready-made picture
// and says it is tuned; Preview on my masses builds the tuned style on demand, Build in the model runs ArchStyle with
// Mix=, Work= and Strength=.

#include <QImage>
#include <QWidget>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/Diagram.h"

class ON_Geometry;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

class ArchStyleWindow : public QWidget {
    Q_OBJECT
public:
    // What a style is built on when it is previewed: the masses (copies the window may keep), their units.
    struct Masses {
        std::vector<std::shared_ptr<const ON_Geometry>> list;
        double unitsPerMetre = 1000;
        QString what;   // "2 selected masses" or "the sample slab ..."
        QString error;  // nothing to build on
    };
    struct Hooks {
        // The masses now (the selected closed solids, else the sample slab).
        std::function<Masses()> masses;
        // Builds the style on the masses in the model (the sample mass added first when none is selected); the message.
        std::function<QString(const std::string& style)> build;
        // Changes when the model's selection does.
        std::function<QString()> selectionKey;
        // Card 65C: builds with Typology=Keep or Regroup (when set, Build in the model calls it instead of build).
        std::function<QString(const std::string& style, bool regroup)> buildWith;
        // Card 65F: builds a composed style: ArchStyle's options ("Style=x Mix=y:0.3 Work=A_Work Strength=70"); used
        // when the style is mixed, a work is picked or the strength is under 100 %.
        std::function<QString(const std::string& options, bool regroup)> buildOptions;
    };
    ArchStyleWindow(QWidget* parent, Hooks hooks);
    ~ArchStyleWindow() override;
    // Ticks these (ids or names; empty: what was ticked last, else the default set) and shows them.
    void showStyles(const std::vector<std::string>& styles);
    std::vector<std::string> ticked() const;
    int styleCount() const { return m_count; }
    // For tests: the filter typed, the row made current, the build pressed, the preview started or cancelled.
    void setFilter(const QString& text);
    bool pick(const std::string& id);
    void buildCurrent();
    void previewCurrent();
    void cancelPreview();
    bool previewRunning() const { return m_running; }
    QString status() const;
    // Card 65C: Mass: Keep (false) or Regroup by style (true); remembered between sessions.
    bool regroup() const;
    void setRegroup(bool on);
    // What the window says of the picked style's type on the masses now (empty when they suit it, or Regroup is on).
    QString typeWarning() const;
    // What each ticked style shows: "ready" (its ready-made picture), "stale" (the picture, older than the style),
    // "live" (built on the masses here), "none" (no picture: an own style not previewed yet).
    QString shownAs(const std::string& id) const;
    // How many ticked styles have a picture on the board now.
    int picturesShown() const;
    // The board as drawn (the pictures side by side with their names).
    const QImage& board() const { return m_boardImage; }
    // Card 65F: tuning the picked style. Mix: a second style (id or name; empty: none) and its weight (0-100 %); Work:
    // one of the picked style's works (empty: none); Strength 0-100 %. Each false when the value is not one it lists.
    bool setMix(const std::string& with, int weightPercent);
    bool setWork(const std::string& work);
    void setStrength(int percent);
    std::vector<std::string> works() const;  // the picked style's works, as the Work list shows them
    bool tuned() const;                       // anything set off its plain value
    std::string composedOptions() const;      // as ArchStyle's options
    // Keeps the composed style as the user's own under this name (the user's styles folder); the new id, or empty with
    // the reason in the status line.
    std::string saveAsMine(const QString& name);

protected:
    void changeEvent(QEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void showEvent(QShowEvent* e) override;

private:
    struct Picture {
        QImage image;
        QString kind;   // ready, stale, live, none
        QString fit;    // "3 of 5 criteria"
        QString note;   // "on 2 selected masses" ...
        QString tune;   // card 65F: the tuning it was made with (ArchStyle's options)
    };
    void fillTree();
    void applyFilter();
    void ticksChanged(QTreeWidgetItem* item);
    void currentChanged();
    void refreshBoard();
    Picture pictureOf(const std::string& id) const;
    void previewFinished(int generation, const std::string& id, std::shared_ptr<dn::DiagramSheet> sheet, QString fit, QString note, QString why, double seconds);
    void exportPng();
    void updateTypeWarning();
    QString nameOf(const std::string& id) const;
    QTreeWidgetItem* itemOf(const std::string& id) const;
    // Card 65F.
    std::string currentId() const;
    void fillWorks();
    void tuningChanged();
    QString tuneNote() const;
    QStringList tuneParts() const;  // "mixed with Art Deco at 40 %", "work: ...", "strength 60 %"
    QComboBox* m_mixWith = nullptr;
    class QSlider* m_mixWeight = nullptr;
    QLabel* m_mixLabel = nullptr;
    QComboBox* m_work = nullptr;
    class QSlider* m_strength = nullptr;
    QLabel* m_strengthLabel = nullptr;
    QLabel* m_tuneNote = nullptr;
    QPushButton* m_save = nullptr;
    std::string m_worksFor = "";  // the style the Work list is for
    Hooks m_hooks;
    QLineEdit* m_search = nullptr;
    QTreeWidget* m_tree = nullptr;
    QLabel* m_info = nullptr;
    QLabel* m_tickedLabel = nullptr;
    QComboBox* m_view = nullptr;
    QComboBox* m_detail = nullptr;
    QComboBox* m_typology = nullptr;  // card 65C
    QLabel* m_typeWarn = nullptr;
    QLabel* m_masses = nullptr;
    QScrollArea* m_scroll = nullptr;
    QLabel* m_picture = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_build = nullptr;
    QPushButton* m_previewButton = nullptr;
    QWidget* m_progressRow = nullptr;
    QProgressBar* m_progress = nullptr;
    QLabel* m_progressLabel = nullptr;
    QImage m_boardImage;
    std::map<std::string, Picture> m_live;  // built here, by style id
    int m_count = 0;
    bool m_filling = false;
    // The preview run.
    std::thread m_thread;
    std::shared_ptr<std::atomic<bool>> m_cancel;
    bool m_running = false;
    int m_runGeneration = 0;
    std::string m_runId;
    QString m_selectionKey;
};
