// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77S (docs/commands/ui_placement.md): the status bar in a narrower window (src/StatusBarFit.h). A bar with the
// window's own switches, in English and in Chinese, at 1280 to 2000 points, the AI mark and the box select mark on and
// off, with a readout and without: nothing overlaps or is cut, what must stay stays, the rest is in the » menu with its
// state, and at 2000 the bar is as it is without the fitting. Called from the panel tests' main
// (tests/test_layers_panel.cpp); DNURBS_PANEL_77S=1 runs it alone, DNURBS_77S_SHOT=<file.png> saves the bars.
#include <QAction>
#include <QApplication>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QStatusBar>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>

#include "PickModeSwitch.h"
#include "StatusBarFit.h"
#include "ToolTabBar.h"
#include "core/Command.h"
#include "core/SelectionFilter.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
QString g_where;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_status_bar_77s.cpp line %d: %s (%s)\n", line, what, qPrintable(g_where));
    }
}
#define CHECK(x) check((x), #x, __LINE__)

struct Bar {
    std::unique_ptr<QStatusBar> sb = std::make_unique<QStatusBar>();
    PickModeSwitch* pick = nullptr;
    ElidedLabel* readout = nullptr;
    QToolButton* layer = nullptr;
    QToolButton* badge = nullptr;
    StatusBarFit* fit = nullptr;
    int under = -1;  // the WhereIs button's place (-1: at the window's end, as it is)

    QToolButton* button(const char* name, const QString& text, int checked = -1)
    {
        auto* b = new QToolButton;
        b->setObjectName(QLatin1String(name));
        b->setText(text);
        b->setAutoRaise(true);
        if (checked >= 0) {
            b->setCheckable(true);
            b->setChecked(checked);
            b->setStyleSheet(QStringLiteral("QToolButton:checked { font-weight: bold; background: #dcdcdc; }"));
        }
        sb->addWidget(b);
        return b;
    }
    // As MainWindow::buildStatusBar and the hooks after it put them.
    Bar(bool zh, bool fitted)
    {
        auto t = [zh](const char* en, const char* cn) { return QString::fromUtf8(zh ? cn : en); };
        sb->setSizeGripEnabled(false);
        sb->setStyleSheet(QStringLiteral("QStatusBar QToolButton { border: 1px solid #c4c4c4; border-radius: 3px; padding: 1px 3px; background: #f7f7f7; margin: 0; }"));
        auto* caption = new QLabel(QStringLiteral(" CPlane "));
        caption->setObjectName(QStringLiteral("cplaneCaption"));
        sb->addWidget(caption);
        auto* coords = new QLabel(QStringLiteral("x 0.00  y 0.00  z 0.00"));
        coords->setObjectName(QStringLiteral("coords"));
        sb->addWidget(coords);
        coords->ensurePolished();
        coords->setFixedWidth(coords->fontMetrics().horizontalAdvance(QStringLiteral("x -0000.00  y -0000.00  z -0000.00")) + 8);
        button("unitsButton", QStringLiteral("mm"));
        layer = button("layerStatus", QString::fromUtf8("■ Default"));
        layer->setProperty("fullText", layer->text());
        button("gridSnapButton", t("Grid Snap", "锁定格点"), 0);
        button("orthoButton", t("Ortho", "正交"), 0);
        button("planarButton", t("Planar", "压平"), 0);
        button("osnapButton", t("Osnap", "物件锁点"), 1);
        button("smartTrackButton", QStringLiteral("SmartTrack"), 0);
        button("gumballButton", t("Gumball (Object)", "操作轴（物件）"), 1);
        button("autoCPlaneButton", t("Auto CPlane (Object)", "自动工作平面（物件）"), 0);
        button("recordHistoryButton", t("Record History", "记录历史记录"), 1);
        button("filterButton", t("Filter", "筛选器"));
        button("rotateSnap", t("Rotate free", "旋转 自由"));
        pick = new PickModeSwitch({}, sb.get());
        sb->insertWidget(0, pick);
        button("symmetryButton", t("Sym Off", "对称 关"));
        button("softButton", t("Soft", "柔性"), 0);
        readout = new ElidedLabel;
        readout->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        sb->addWidget(readout, 1);
        button("sketchButton", t("Sketch", "草图"), 0);
        auto* drag = button("dragModeButton", t("Drag: CPlane", "拖动：工作平面"));
        auto* list = new QMenu(drag);
        list->addAction(QStringLiteral("World"));
        drag->setMenu(list);
        drag->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; width: 0px; }"));
        if (!fitted) return;
        badge = new QToolButton(sb.get());
        badge->setObjectName(QStringLiteral("aiBadge"));
        badge->setText(QStringLiteral("AI"));
        badge->hide();
        auto* slot = new QWidget(sb.get());
        slot->setObjectName(QStringLiteral("aiBadgeSlot"));
        slot->hide();
        sb->addPermanentWidget(slot);
        slot->hide();
        fit = new StatusBarFit(sb.get(), pick, layer, readout);
        fit->setBadge(badge, slot, [this] { return QRect(under >= 0 ? under : sb->width() - 34, -30, 28, 20); });
    }
    void show(int width)
    {
        sb->resize(width, 32);
        sb->show();
        if (fit) fit->findChild<QTimer*>(QStringLiteral("release"))->setInterval(1);  // not 1.5 s
        for (int i = 0; i < 4; ++i) {
            QApplication::processEvents();
            QThread::msleep(1);
        }
    }
    QWidget* at(const char* name) const { return sb->findChild<QWidget*>(QLatin1String(name)); }
    QList<QWidget*> shown() const
    {
        QList<QWidget*> out;
        for (QWidget* w : sb->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
            if (w->isVisible() && w->objectName() != u"aiBadgeSlot" && w->width() > 0) out << w;
        std::sort(out.begin(), out.end(), [](QWidget* a, QWidget* b) { return a->x() < b->x(); });
        return out;
    }
    QStringList left() const
    {
        QStringList s;
        for (QToolButton* b : fit->leftOut()) s << b->objectName();
        return s;
    }
};

// Nothing over anything else, nothing past the bar's ends, no text cut.
void whole(const Bar& b)
{
    const QList<QWidget*> w = b.shown();
    for (int i = 0; i < w.size(); ++i) {
        if (i && w[i - 1]->geometry().right() >= w[i]->x()) {
            std::printf("    %s runs into %s\n", qPrintable(w[i - 1]->objectName()), qPrintable(w[i]->objectName()));
            CHECK(false);
        }
        CHECK(w[i]->x() >= 0 && w[i]->geometry().right() < b.sb->width());
        if (w[i] != b.readout && w[i] != b.badge && w[i]->width() < w[i]->sizeHint().width()) {
            std::printf("    %s is %d wide, its text needs %d\n", qPrintable(w[i]->objectName()), w[i]->width(), w[i]->sizeHint().width());
            CHECK(false);
        }
    }
    CHECK(b.readout->shownText() == b.readout->text());
    for (const char* name : {"pickMode", "coords", "unitsButton", "layerStatus", "gridSnapButton", "orthoButton", "osnapButton", "gumballButton"})
        CHECK(b.at(name) && b.at(name)->isVisible());
    // Each switch is on the bar or in the menu, never both nor neither.
    const QStringList left = b.left();
    for (const QString& name : StatusBarFit::dropOrder())
        if (auto* s = qobject_cast<QToolButton*>(b.sb->findChild<QWidget*>(name))) CHECK(s->isVisible() != left.contains(name));
    CHECK(b.fit->moreButton()->isVisible() == !left.isEmpty());
}
}  // namespace

void statusBarFitChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    QList<QPixmap> shots;
    for (const bool zh : {false, true}) {
        Bar plain(zh, false), b(zh, true);
        // Wide: as it is without the fitting, everything there, no » button.
        g_where = zh ? QStringLiteral("zh 2000") : QStringLiteral("en 2000");
        plain.show(2000);
        b.show(2000);
        CHECK(b.left().isEmpty() && !b.fit->moreButton()->isVisible() && b.pick->names() == PickModeSwitch::Names::All);
        const QList<QWidget*> pw = plain.shown(), bw = b.shown();
        CHECK(pw.size() == bw.size());
        for (int i = 0; i < std::min(pw.size(), bw.size()); ++i) CHECK(pw[i]->objectName() == bw[i]->objectName() && pw[i]->geometry() == bw[i]->geometry());

        for (const bool ai : {false, true})
            for (const bool box : {false, true}) {
                QStringList before;
                for (const int width : {2000, 1900, 1728, 1600, 1512, 1440, 1400, 1366, 1280}) {
                    g_where = QStringLiteral("%1 %2%3%4").arg(zh ? "zh" : "en").arg(width).arg(ai ? " AI" : "", box ? " box" : "");
                    b.pick->showState(dn::kFilterAll, box);
                    b.fit->showBadge(ai);
                    b.readout->clear();
                    b.show(width);
                    whole(b);
                    if (width >= 1900) CHECK(b.left().isEmpty());
                    // A fixed order: what was left out stays out as the window gets narrower.
                    const QStringList left = b.left();
                    for (const QString& s : before) CHECK(left.contains(s));
                    for (const QString& s : left)
                        for (const QString& t : StatusBarFit::dropOrder().mid(1, StatusBarFit::dropOrder().indexOf(s) - 1)) CHECK(left.contains(t));
                    before = left;
                    CHECK(b.sb->minimumWidth() <= 1280);
                    CHECK(b.badge->isVisible() == ai);
                    if (ai) CHECK(b.badge->x() == width - 34);  // under WhereIs: that place is free
                    shots << b.sb->grab();
                    // A command's readout shows whole: a short one moves nothing, a long one gets the room it needs.
                    const int sketch = b.at("softButton")->x();
                    b.readout->setText(QStringLiteral("12.34 mm"));
                    b.show(width);
                    whole(b);
                    CHECK(b.left() == left && b.at("softButton")->x() == sketch);
                    b.readout->setText(QStringLiteral("Length 1234.56 mm   Angle 123.45°"));
                    b.show(width);
                    whole(b);
                    if (ai) CHECK(b.badge->x() == width - 34);
                    shots << b.sb->grab();
                    // Gone: the room is given back a moment later.
                    b.readout->clear();
                    b.show(width);
                    CHECK(b.left() == left);
                }
            }

        // Face, then Object, whose name is longer: its name shows (it had lost it), and the coordinates have not moved.
        g_where = zh ? QStringLiteral("zh modes") : QStringLiteral("en modes");
        b.pick->showState(dn::kFilterAll, false);
        b.show(1280);
        const int coords = b.at("coords")->x();
        for (const unsigned f : {unsigned(dn::SelectSubDFaces), unsigned(dn::kFilterAll), unsigned(dn::SelectSubDEdges), unsigned(dn::kFilterAll)}) {
            b.pick->showState(f, false);
            b.show(1280);
            for (QToolButton* m : b.pick->shownButtons()) CHECK(m->isChecked() == (m->toolButtonStyle() == Qt::ToolButtonTextBesideIcon));
            CHECK(b.at("coords")->x() == coords);
        }

        // The » menu: the same states, and a choice there is a click on the switch.
        g_where = zh ? QStringLiteral("zh menu") : QStringLiteral("en menu");
        b.show(1280);
        QMenu menu;
        b.fit->fillMenu(&menu);
        auto entry = [&](const char* name) -> QAction* {
            for (QAction* a : menu.actions())
                if (a->objectName() == QLatin1String(name)) return a;
            return nullptr;
        };
        auto* history = qobject_cast<QToolButton*>(b.at("recordHistoryButton"));
        CHECK(entry("recordHistoryButton") && entry("recordHistoryButton")->isCheckable() && entry("recordHistoryButton")->isChecked());
        CHECK(b.fit->moreButton()->property("on").toBool());  // a switch that is on is in there: the button shows it
        if (QAction* a = entry("recordHistoryButton")) a->trigger();
        CHECK(!history->isChecked());
        b.fit->refit();
        CHECK(!b.fit->moreButton()->property("on").toBool());
        CHECK(entry("planarButton") && !entry("planarButton")->isChecked());
        // Drag's list, once Drag has no room either (how wide that is hangs on the system's fonts).
        auto dragsList = [&] { return std::any_of(menu.actions().begin(), menu.actions().end(), [](QAction* a) { return a->menu() && a->menu()->actions().size() == 1; }); };
        for (int width = 1280; width > 900 && !dragsList(); width -= 40) {
            b.show(width);
            b.fit->fillMenu(&menu);
        }
        CHECK(dragsList());
        b.show(1280);
        history->setChecked(true);

        // WhereIs pushed into the middle (the live sync box beside it): the mark moves to the nearest free spot.
        g_where = zh ? QStringLiteral("zh badge") : QStringLiteral("en badge");
        b.fit->showBadge(true);
        b.under = 600;
        b.show(1280);
        whole(b);
        CHECK(b.badge->x() > 600);
        b.under = -1;
        // A long layer name is shortened, and whole again when there is room.
        const QString name = QString::fromUtf8("■ Architecture::Level 12::External walls::Brick, outer leaf");
        b.layer->setProperty("fullText", name);
        b.layer->setText(name);
        b.show(1280);
        whole(b);
        b.show(2600);
        CHECK(b.layer->text() == name);
        // BlockEdit's bar at the right end: the mark stands left of it.
        auto* block = new QLabel(QString::fromUtf8("Editing block “Window 900 x 2100”   Done   Discard"));
        block->setObjectName(QStringLiteral("block"));
        b.sb->addPermanentWidget(block);
        for (const int width : {1280, 1440, 2000}) {
            b.show(width);
            whole(b);
            CHECK(b.badge->geometry().right() < block->x());
        }
    }
    // The toolbar tabs: all whole and spread as Qt would with room, closer together in less, scrolled only below that.
    {
        g_where = QStringLiteral("toolbar tabs");
        ToolTabBar tabs;
        tabs.setDocumentMode(true);
        int names = 0;
        for (int i = 0; i < 27; ++i) {
            const QString name = i % 3 ? QStringLiteral("Cut") : QStringLiteral("Viewport Layout");
            tabs.addTab(name);
            names += tabs.fontMetrics().horizontalAdvance(name);
        }
        const auto total = [&](int width) {
            tabs.resize(width, 24);
            tabs.show();
            QApplication::processEvents();
            return tabs.tabRect(26).right() + 1 - tabs.tabRect(0).left();
        };
        const int natural = total(6000), least = std::min(natural, names + 27 * tabs.leastRoom());
#ifdef Q_OS_MACOS
        CHECK(natural > least + 100);
#endif
        if (natural > least + 100) {  // (Fusion, on Linux, has no room to give: its names would be cut)
            const int between = total((natural + least) / 2);
            CHECK(between <= (natural + least) / 2 && between > least);
        }
        CHECK(tabs.tabText(0) == QStringLiteral("Viewport Layout") && tabs.tabRect(0).width() >= tabs.fontMetrics().horizontalAdvance(tabs.tabText(0)) + ToolTabBar::kLeastRoom);
        CHECK(total(least - 200) == least);  // never closer: it scrolls
        CHECK(tabs.minimumSizeHint().width() <= 200);  // the window's width is not held up by the names
        CHECK(total(6000) == natural);
    }
    if (const char* file = std::getenv("DNURBS_77S_SHOT"); file && *file) {
        QPixmap all(2000, int(shots.size()) * 34);
        all.fill(Qt::white);
        QPainter p(&all);
        for (int i = 0; i < shots.size(); ++i) p.drawPixmap(0, i * 34, shots[i]);
        p.end();
        all.save(QString::fromLocal8Bit(file));
    }
}
