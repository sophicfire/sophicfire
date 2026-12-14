// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39X2 (docs/commands/batch39_plan.md, "39X2 建模思路面板"): the modeling-strategy storyboard window. A 2D board over
// the reference image holds the lines (three tools only: select, polyline, curve; a line clicked back to its start is a
// face, an open one a direction, ends dragged together join); a row of frames below holds the steps, each with its
// schematic drawn here from its lines (this frame's lines in the accent colour, the others faint) and, once built, the
// model's shot beside it. The data is core/Storyboard.h's Board; the window says what the user changed and asked for.

#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include <functional>
#include <string>

#include "core/Storyboard.h"

class StrategyBoardCanvas;


namespace dn::board {
// The methods a frame's method is picked from (any text is allowed too).
QStringList methodChoices();
}  // namespace dn::board

class StrategyBoard : public QWidget {
public:
    enum class Mode { Overlay, SideBySide };
    enum class Tool { Select, Polyline, Curve };
    explicit StrategyBoard(QWidget* parent = nullptr);

    // Shows this board (the AI wrote it, a file was opened): the selection and the view are kept where they still fit.
    void setBoard(const dn::board::Board& b);
    const dn::board::Board& board() const { return m_board; }
    void setMode(Mode m);
    Mode mode() const { return m_mode; }
    void setImageOpacity(double t);  // 0 a clean board, 1 the photo as it is
    void setInvertPhoto(bool on);
    void selectFrame(int i);  // -1 none
    int selectedFrame() const { return m_frame; }
    void setTool(Tool t);

    // The user changed the board (`what`, in words): already applied to board() (the frames after it marked stale).
    std::function<void(const std::string& what)> changed;
    // The user asked: "confirm", "hand_over", "ask_draft" (an empty board: let the AI draw first), "run_to" (frame).
    std::function<void(const std::string& action, int frame)> asked;
    // "Add image…" picked a file (the window's owner may copy it next to the model); returns the path to keep.
    std::function<QString(const QString& picked)> imageAdded;
    std::function<bool()> aiListening;
    std::function<int()> aiConnection;   // 0 no AI client connected, 1 only ones older than the storyboard tool, 2 a current one
    std::function<QString()> lastInfo;   // the last storyboard kept over a restart ("5 frames · date"), empty when none
    std::function<void()> openLast, openFile, saveFile;  // an AI client is waiting on the board right now (storyboard op=wait)

    // What "Copy the request for the AI" copies: worded by what the user asked (draft, complete, build, build up to a frame).
    QString aiRequest() const;

    // The user's actions, as the window does them (also for tests and the control socket's storyboard_ui).
    void userMovePoint(int line, int point, const QPointF& to);  // image pixels; snaps a line's end onto another's
    void userAddLine(int frame, const QVector<QPointF>& points, bool curve, bool closed);
    void userSetFrame(int frame, const QString& title, const QString& does, const QString& method, const QString& targets);
    void userAddFrame(int at);
    void userDeleteFrame(int frame);
    void userMoveFrame(int from, int to);
    void userAsk(const std::string& action, int frame = -1);
    void userSetBuildWithoutConfirm(bool on);
    void userClickBoard(const QPointF& imagePx);  // tests: a real click on the board at an image point
    // Card 39X3, tests: frame `from` dragged with real mouse events (press, moves, release) to the gap before card `slot`
    // (the number of cards: after the last). The insert marker's x in the strip while it was over the gap, -1 if none.
    int userDragFrame(int from, int slot);
    // Card 39X3: Ctrl+Z / Shift+Ctrl+Z in the window (not in a text field): the model's undo, which reaches the board's
    // changes in time order (each is an undo step of the document).
    std::function<void(bool redo)> undoAsked;

    // For the design screenshots: a control point shown hovered, or being dragged (its handles shown).
    void showPointState(int line, int point, bool dragging);
    // The note of frame i opened in full (as a click on it does).
    void openNote(int frame);

    static dn::board::Board chairExample(const QString& imagePath);

protected:
    void keyPressEvent(QKeyEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void changeEvent(QEvent* e) override;

private:
    friend class StrategyBoardCanvas;
    void rebuild();
    void editFrame(int i);
    void frameMenu(int i, const QPoint& global);
    void methodMenu(int i, const QPoint& global);
    void imageMenu(const QPoint& global);
    void addImageFromDialog();     // the user, 2026-11-25: adding the reference image is the first, plain step
    void addImagePath(QString path);
    void userChanged(int frame, const std::string& what);
    // card 39X3: a frame card dragged in the strip; the gap (0 .. frames) the mouse is over
    int dropSlot(const QPoint& global) const;
    void frameDragMoved(int from, const QPoint& global);
    void frameDragDropped(int from, const QPoint& global);
    const QImage& image(int i);
    double snapTolerance() const;
    dn::board::Board m_board;
    Mode m_mode = Mode::Overlay;
    Tool m_tool = Tool::Select;
    int m_frame = -1;
    int m_editFrame = -1;
    class QScrollArea* m_scroll = nullptr;  // the frames' strip (its scroll position is kept over a rebuild)
    class QLabel* m_status = nullptr;
    class QAbstractButton* m_copyAsk = nullptr;
    bool m_copied = false;
    void updateStatus();  // the frame whose sentence is being typed on its card
    int m_imageIndex = 0;
    double m_opacity = -1;  // -1: the theme's default
    bool m_invert = false;
    QVector<QImage> m_images;
    QStringList m_imagePaths;
    StrategyBoardCanvas* m_canvas = nullptr;
    bool m_rebuildQueued = false;
};
