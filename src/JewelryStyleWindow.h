// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66A (docs/commands/batch66_jewelry_language.md "66A"): the Jewelry window, built like the Architectural style
// window (ArchStyleWindow.h). Everything in one place:
//   - left, every jewelry type and style (data/jewelry_styles), grouped as the blind test groups them (ring types, other
//     pieces, periods, techniques), searched in either language by name, alias, period or keyword; up to 8 ticked;
//   - right, the ticked ones side by side: each one's ready-made picture (data/jewelry_styles/previews: a style on the
//     four test pieces, a type on its own piece from two sides), with its criteria passed, weight and carats;
//   - the picked one's summary, how it differs from its near relatives, its weight and carats on each piece and the
//     production checks (card 66E: check jewelry_ready for casting on the piece shown, worked out on a thread of its own
//     the first time an entry is picked, then kept);
//   - "Preview on the selected ring": the picked one made on the ring circle selected in the model (RingSize's), on a
//     thread of its own with progress and Cancel; its picture replaces the ready-made one, marked;
//   - "Build in the model": JewelryStyle Style= Piece= (the main window runs it).
// Browsing builds nothing; the window opens at once.

#include <QImage>
#include <QWidget>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "opennurbs.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QTreeWidget;
class QTreeWidgetItem;

class JewelryStyleWindow : public QWidget {
    Q_OBJECT
public:
    // The ring circle a preview is made on (model units, `scale` model units a millimetre), or why there is none.
    struct Ring {
        std::optional<ON_Circle> circle;
        double scale = 1;
        QString what;   // "the selected ring circle (US 7)"
        QString error;  // nothing selected that is a ring circle
    };
    struct Hooks {
        std::function<Ring()> ring;
        // Builds the entry on a piece in the model (ring, pendant, earrings, bangle); the message.
        std::function<QString(const std::string& id, const std::string& piece)> build;
    };
    JewelryStyleWindow(QWidget* parent, Hooks hooks);
    ~JewelryStyleWindow() override;
    // Ticks these (ids or names; empty: what was ticked last, else a default set) and shows them.
    void showEntries(const std::vector<std::string>& ids);
    std::vector<std::string> ticked() const;
    int entryCount() const { return m_count; }
    // For tests and the control channel.
    void setFilter(const QString& text);
    bool pick(const std::string& id);
    std::string currentId() const;
    void setPiece(const std::string& piece);   // the piece Build makes (ring, pendant, earrings, bangle)
    std::string piece() const;
    void buildCurrent();
    void previewCurrent();
    void cancelPreview();
    bool previewRunning() const { return m_running; }
    QString status() const;
    QString infoText() const;
    // "ready", "stale", "live", "none" for a ticked entry.
    QString shownAs(const std::string& id) const;
    int picturesShown() const;
    const QImage& board() const { return m_boardImage; }
    // Card 66E: the production check's lines for an entry on a piece (empty while it is not worked out yet), and
    // whether one is being worked out.
    QString readyText(const std::string& id, const std::string& piece) const;
    bool readyCheckRunning() const { return m_checkRunning; }

protected:
    void resizeEvent(class QResizeEvent* e) override;
    void showEvent(class QShowEvent* e) override;

private:
    struct Picture {
        QImage image;
        QString kind, fit, weight, note;
    };
    void fillTree();
    void applyFilter();
    void ticksChanged(QTreeWidgetItem* item);
    void currentChanged();
    void refreshBoard();
    Picture pictureOf(const std::string& id) const;
    QString nameOf(const std::string& id) const;
    QTreeWidgetItem* itemOf(const std::string& id) const;
    void previewFinished(int generation, const std::string& id, QImage image, QString fit, QString weight, QString why, double seconds);
    void startReadyCheck(const std::string& id, const std::string& piece);

    Hooks m_hooks;
    QLineEdit* m_search = nullptr;
    QTreeWidget* m_tree = nullptr;
    QLabel* m_tickedLabel = nullptr;
    QLabel* m_info = nullptr;
    QLabel* m_checks = nullptr;
    QComboBox* m_piece = nullptr;
    QPushButton* m_build = nullptr;
    QPushButton* m_previewButton = nullptr;
    QWidget* m_progressRow = nullptr;
    QProgressBar* m_progress = nullptr;
    QLabel* m_progressLabel = nullptr;
    QScrollArea* m_scroll = nullptr;
    QLabel* m_picture = nullptr;
    QLabel* m_status = nullptr;
    QImage m_boardImage;
    std::map<std::string, Picture> m_live;
    int m_count = 0;
    bool m_filling = false;
    std::thread m_thread;
    std::shared_ptr<std::atomic<bool>> m_cancel;
    bool m_running = false;
    int m_runGeneration = 0;
    std::string m_runId;
    // Card 66E: the production checks, by "<id>|<piece>", worked out one at a time on m_checkThread.
    std::map<std::string, QString> m_ready;
    std::thread m_checkThread;
    std::shared_ptr<std::atomic<bool>> m_checkCancel;
    bool m_checkRunning = false;
    std::string m_checkWanted;
};
