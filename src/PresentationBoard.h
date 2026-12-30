// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card SHOW-BOARD (docs/commands/presentation_board.md): the Presentation Board window. The presentation's stops
// (core/RenderShow.h, the same list the render window's Presentation list edits) as a storyboard: a picture each with its
// title, caption and time, in sections; dragged into order, written on in place, exported as storyboard sheets (PDF).
// The pictures come from the render window (Hooks::pictures) and are kept in memory only; one that no longer shows the
// model or the stop's settings is marked and drawn again when the user asks.
#include <QHash>
#include <QImage>
#include <QPixmap>
#include <QSet>
#include <QWidget>
#include <functional>
#include <vector>

#include "core/RenderShow.h"
#include "core/ShowSheetLayout.h"

class QLabel;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QTimer;
namespace dn {
class Document;
}

class PresentationBoard : public QWidget {
    Q_OBJECT
public:
    struct Hooks {
        std::function<void(const dn::render::Show& show, const QString& undoName)> setShow;  // one undo step
        std::function<QString(QString* why)> addView;  // a named view of the render window's camera now; its name, or empty
        std::function<void(int from)> play;            // full screen from that stop (0-based)
        std::function<void(int stop)> preview;         // that stop in the render window
        std::function<void(int stop)> chosen;          // a stop chosen here
        // Pictures of these stops, each given as it comes (false: stop); false and `why` when it could not.
        std::function<bool(const dn::render::Show& show, const std::vector<int>& stops, QSize size,
                           const std::function<bool(int stop, const QImage& picture)>& each, QString* why)> pictures;
        std::function<QString()> project;              // the name the sheets start with
        // The PDF: false and `why` when it failed; `progress` after each picture (false: stop); `said`: a line for the user.
        std::function<bool(const QString& path, const dn::render::SheetOptions& options, const std::function<bool(int done, int total)>& progress,
                           QString* said, QString* why)> exportSheets;
        std::function<QString()> folder;               // where the PDF's file window starts
    };
    PresentationBoard(dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);

    void refresh();             // from the document: only what changed is touched, so typing goes on
    int current() const { return m_current; }
    void setCurrent(int i);     // chosen elsewhere: no `chosen` back
    bool busy() const { return m_busy; }
    // Draws the pictures that are missing (`stale` too: those out of date). It returns when they are done.
    void updatePictures(bool stale);
    bool pictureStale(int stop) const;    // out of date, or none
    bool hasPicture(int stop) const;
    void exportDialog();

protected:
    void showEvent(QShowEvent* e) override;
    void closeEvent(QCloseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Card;
    struct Header;
    void change(const std::function<bool(dn::render::Show&)>& f, const QString& undoName);
    void choose(int i);
    void rebuild();
    void fill();
    void place();
    void fillPictures();
    void setBusy(bool on);
    void message(const QString& text, bool trouble = false);
    void addStops(const std::vector<std::string>& views, const QString& undoName);
    void addNamedViews();
    void removeStop(int i);
    void stopMenu(int i, const QPoint& global);
    void beginSection(int i);
    void commitTexts();
    QPixmap pictureOf(int stop) const;
    // Dragging: a card (a stop) or a header (a whole section), and where it would go.
    void dragPress(int stop, int section, const QPoint& global);
    void dragMove(const QPoint& global);
    void dragRelease(const QPoint& global);
    void findDrop(const QPoint& at);

    dn::Document& m_doc;
    Hooks m_hooks;
    dn::render::Show m_show;
    std::string m_text;                    // the show as last read
    QString m_model;                       // the model's stamp
    std::vector<std::string> m_keys;       // each stop's picture key now
    QHash<QString, QPixmap> m_pictures;    // by key
    QHash<QString, QString> m_lastOf;      // a view's last picture: its key
    QSet<QString> m_tried;                 // views whose first picture did not come: not asked for by itself again
    QSet<QString> m_folded;                // sections folded, by name
    std::vector<Card*> m_cards;
    std::vector<Header*> m_headers;
    int m_current = -1;
    bool m_busy = false, m_cancelled = false, m_filling = false, m_firstAsked = false;

    int m_pressStop = -1, m_pressSection = -1;
    QPoint m_pressAt;
    bool m_dragging = false;
    int m_dropBefore = -1;
    std::string m_dropSection;
    QRect m_dropMark;

    QLabel* m_summary = nullptr;
    QLabel* m_message = nullptr;
    QPushButton* m_add = nullptr;
    QPushButton* m_named = nullptr;
    QPushButton* m_update = nullptr;
    QPushButton* m_play = nullptr;
    QPushButton* m_export = nullptr;
    QPushButton* m_cancel = nullptr;
    QProgressBar* m_progress = nullptr;
    QScrollArea* m_scroll = nullptr;
    QWidget* m_canvas = nullptr;
    QWidget* m_empty = nullptr;
    QWidget* m_mark = nullptr;
    QTimer* m_poll = nullptr;
    QTimer* m_captions = nullptr;
};
