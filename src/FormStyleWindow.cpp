// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// See FormStyleWindow.h.
#include "FloatAboveMain.h"
#include "FormStyleWindow.h"

#include <QComboBox>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QStandardPaths>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>

#include "DiagramPaint.h"
#include "Language.h"
#include "core/FormPreviews.h"
#include "core/FormSheet.h"
#include "core/FormStyle.h"
#include "core/FormStylePhrase.h"
#include "core/PausedDomains.h"

namespace pv = dn::form::previews;

namespace {

constexpr int kMaxTicked = 8;
constexpr int kIdRole = Qt::UserRole;
constexpr int kSearchRole = Qt::UserRole + 1;
constexpr int kInfoRole = Qt::UserRole + 2;
constexpr int kGroupRole = Qt::UserRole + 3;
const char* const kTickedKey = "formStyles/ticked";
const char* const kShapeKey = "formStyles/shape";
const char* const kSetKey = "formStyles/previewSet";  // card FORMUSE
// A tile of the sheet is 310 x 300 units: the pictures keep that shape.
constexpr double kAspect = 310.0 / 300.0;

bool zh() { return dn::currentLanguage() == u"zh_CN"; }

struct Entry {
    QString id, name, nameZh, summary, summaryZh, group, people, search;
};

std::vector<Entry> entries()
{
    std::vector<Entry> out;
    const dn::style::Library& lib = dn::style::forms();
    for (const std::string& sid : lib.allIds()) {
        if (sid == "neutral") continue;  // the base every language lays itself over, not one to choose
        if (dn::paused::formStyleHiddenInUi(sid)) continue;  // card 58E: a dropped domain's language (vehicles, shoes)
        const bool own = lib.originOf(sid) != dn::style::Origin::Library;
        const std::string text = own ? lib.ownStyleText(sid) : lib.libraryText(sid);
        const QJsonObject o = QJsonDocument::fromJson(QByteArray::fromStdString(text)).object();
        const QJsonObject a = o.value(QStringLiteral("about")).toObject();
        Entry e;
        e.id = QString::fromStdString(sid);
        e.name = a.value(QStringLiteral("name")).toString(e.id);
        e.nameZh = a.value(QStringLiteral("name_zh")).toString();
        e.summary = a.value(QStringLiteral("summary")).toString();
        e.summaryZh = a.value(QStringLiteral("summary_zh")).toString();
        e.group = QString::fromStdString(dn::form::say::groupOf(sid));
        if (e.group.isEmpty()) e.group = QStringLiteral("hard-surface");
        QStringList people;
        for (const auto& v : a.value(QStringLiteral("references")).toArray()) people << v.toString();
        e.people = people.join(QStringLiteral(", "));
        QStringList words{e.id, e.name, e.nameZh, a.value(QStringLiteral("family")).toString(), e.summary, e.summaryZh, e.people};
        for (const char* key : {"aliases", "keywords"})
            for (const auto& v : a.value(QLatin1String(key)).toArray()) words << v.toString();
        e.search = words.join(u' ').toLower();
        out.push_back(e);
    }
    return out;
}

QString label(const Entry& e)
{
    if (e.nameZh.isEmpty() || e.nameZh == e.name) return e.name;
    return zh() ? QStringLiteral("%1  %2").arg(e.nameZh, e.name) : QStringLiteral("%1  %2").arg(e.name, e.nameZh);
}

QString groupTitle(const QString& g, int n)
{
    if (g == u"hard-surface") return qtr("Hard surface (%1)", n);
    if (g == u"organic-hard-surface") return qtr("Organic hard surface (%1)", n);
    if (g == u"sculpture") return qtr("Sculpture (%1)", n);
    if (g == u"designer") return qtr("Designers (%1)", n);
    if (g == u"sculptor") return qtr("Sculptors (%1)", n);
    return qtr("My form languages (%1)", n);
}

QString info(const Entry& e)
{
    const QString summary = zh() && !e.summaryZh.isEmpty() ? e.summaryZh : e.summary;
    QString people = e.people.isEmpty() ? QString() : QStringLiteral("<br><span style='color:#888'>%1</span>").arg(qtr("After: %1", e.people).toHtmlEscaped());
    return QStringLiteral("<b>%1</b><br>%2%3").arg(label(e).toHtmlEscaped(), summary.toHtmlEscaped(), people);
}

QTreeWidgetItem* groupItem(QTreeWidget* tree, const QString& title, const QString& key)
{
    auto* g = new QTreeWidgetItem(tree, {title});
    QFont f = g->font(0);
    f.setBold(true);
    g->setFont(0, f);
    g->setFlags(Qt::ItemIsEnabled);
    g->setData(0, kGroupRole, key);
    return g;
}

QString liveKey(const std::string& id, int shape) { return QString::fromStdString(id) + u'|' + QString::number(shape); }

// The rectangle of the aspect's shape, as large as fits in `r`, centred.
QRect fitted(const QRect& r, double aspect)
{
    int w = r.width(), h = int(std::floor(r.width() / aspect));
    if (h > r.height()) h = r.height(), w = int(std::floor(r.height() * aspect));
    return QRect(r.x() + (r.width() - w) / 2, r.y() + (r.height() - h) / 2, std::max(w, 1), std::max(h, 1));
}

// The picture area: the ticked languages' pictures side by side (as large as the area lets them be, the labels in their
// bands always inside it), or one big with its description beside it. Painted, not scrolled.
class Board : public QWidget {
public:
    explicit Board(QWidget* parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("formStyleBoard"));
        setMinimumSize(320, 240);
        setAutoFillBackground(true);
        QPalette p = palette();
        p.setColor(QPalette::Window, QColor(0xf4, 0xf4, 0xf2));
        setPalette(p);
        m_desc = new QLabel(this);
        m_desc->setObjectName(QStringLiteral("formStyleDescription"));
        m_desc->setWordWrap(true);
        m_desc->setTextFormat(Qt::RichText);
        m_desc->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        m_desc->setStyleSheet(QStringLiteral("QLabel { color: #222; background: #fbfbfa; border-radius: 6px; padding: 10px; }"));
        m_desc->hide();
    }
    std::function<void(const std::string&)> clicked;
    std::function<void(int)> stripClicked;  // card FORMUSE: a picture of the strip (its set)
    void setStrip(std::vector<QImage> strip, int current)
    {
        m_strip = std::move(strip);
        m_stripCurrent = current;
    }
    const std::vector<QRect>& stripRects() const { return m_stripRects; }
    void set(std::vector<FormStyleWindow::Row> rows, bool big, const QString& description, const std::string& current, std::vector<QString> names)
    {
        m_rows = std::move(rows);
        m_big = big;
        m_current = current;
        m_names = std::move(names);
        m_desc->setText(description);
        m_desc->setVisible(big && !m_rows.empty());
        layoutNow();
        update();
    }
    const std::vector<QRect>& rects() const { return m_rects; }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QWidget::resizeEvent(e);
        layoutNow();
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        for (size_t i = 0; i < m_stripRects.size(); ++i)
            if (m_stripRects[i].contains(e->position().toPoint()) && stripClicked) {
                stripClicked(int(i));
                return;
            }
        for (size_t i = 0; i < m_rects.size() && i < m_rows.size(); ++i)
            if (m_rects[i].contains(e->position().toPoint()) && clicked) {
                clicked(m_rows[i].id);
                return;
            }
        QWidget::mousePressEvent(e);
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setRenderHint(QPainter::Antialiasing);
        if (m_rows.empty()) {
            p.setPen(QColor(120, 120, 120));
            p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, qtr("Tick languages on the left to compare them, or click one to see it big."));
            return;
        }
        for (size_t i = 0; i < m_rows.size() && i < m_rects.size(); ++i) {
            const FormStyleWindow::Row& r = m_rows[i];
            const QRect& q = m_rects[i];
            p.fillRect(q, Qt::white);
            if (!r.picture.isNull()) {
                p.drawImage(q, r.picture);
            } else {
                p.setPen(QColor(110, 110, 110));
                const QString name = i < m_names.size() ? m_names[i] : QString::fromStdString(r.id);
                p.drawText(q.adjusted(14, 14, -14, -14), Qt::AlignCenter | Qt::TextWordWrap, name + QStringLiteral("\n\n") + r.why);
            }
            if (!m_big && r.id == m_current) {
                p.setPen(QPen(QColor(40, 110, 220), 2));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(QRectF(q).adjusted(-3, -3, 3, 3), 4, 4);
            }
            if (m_big && i == 0)
                for (size_t k = 0; k < m_stripRects.size() && k < m_strip.size(); ++k) {
                    // Card FORMUSE: the same language on the other bases, small, the one shown big framed.
                    const QRect& sq = m_stripRects[k];
                    p.fillRect(sq, Qt::white);
                    if (!m_strip[k].isNull()) p.drawImage(sq, m_strip[k]);
                    else {
                        p.setPen(QColor(150, 150, 150));
                        p.drawText(sq, Qt::AlignCenter | Qt::TextWordWrap, qtr("no picture"));
                    }
                    p.setPen(QPen(int(k) == m_stripCurrent ? QColor(40, 110, 220) : QColor(200, 200, 200), int(k) == m_stripCurrent ? 2 : 1));
                    p.setBrush(Qt::NoBrush);
                    p.drawRect(QRectF(sq).adjusted(-1, -1, 1, 1));
                }
            if (r.live || r.stale) {
                // A mark in the corner: made on the object just now, or a picture older than its language.
                const QString tag = r.live ? qtr("made just now") : qtr("picture out of date");
                QFont f = p.font();
                f.setPointSizeF(std::max(8.0, f.pointSizeF() - 2));
                p.setFont(f);
                const QRect t = QFontMetrics(f).boundingRect(tag).adjusted(-6, -3, 6, 3);
                const QRect at(q.right() - t.width() - 6, q.top() + 6, t.width(), t.height());
                p.setPen(Qt::NoPen);
                p.setBrush(r.live ? QColor(40, 110, 220) : QColor(190, 120, 30));
                p.drawRoundedRect(at, 4, 4);
                p.setPen(Qt::white);
                p.drawText(at, Qt::AlignCenter, tag);
            }
        }
    }

private:
    void layoutNow()
    {
        m_rects.clear();
        m_stripRects.clear();
        const int gap = 10;
        const QRect area = rect().adjusted(gap, gap, -gap, -gap);
        if (m_rows.empty() || area.width() < 20 || area.height() < 20) return;
        if (m_big) {
            // The picture as large as fits beside (a wide area) or above (a narrow one) its description.
            const bool beside = area.width() > 1.5 * area.height();
            QRect pic, desc;
            if (beside) {
                const int dw = std::clamp(int(area.width() * 0.34), 220, 380);
                pic = QRect(area.x(), area.y(), area.width() - dw - gap, area.height());
                desc = QRect(area.right() - dw + 1, area.y(), dw, area.height());
            } else {
                const int dh = std::clamp(int(area.height() * 0.3), 110, 220);
                pic = QRect(area.x(), area.y(), area.width(), area.height() - dh - gap);
                desc = QRect(area.x(), area.bottom() - dh + 1, area.width(), dh);
            }
            // Card FORMUSE: a strip of the set (the same language on each base) under the picture.
            if (m_strip.size() > 1 && pic.height() > 260) {
                const int sh = std::clamp(pic.height() / 5, 70, 150);
                const int sw = int(sh * kAspect);
                const int n = int(m_strip.size());
                const int x0 = pic.x() + std::max(0, (pic.width() - (n * sw + (n - 1) * gap)) / 2);
                for (int k = 0; k < n; ++k) m_stripRects.push_back(QRect(x0 + k * (sw + gap), pic.bottom() - sh + 1, sw, sh));
                pic.setHeight(pic.height() - sh - gap);
            }
            const QRect f = fitted(pic, kAspect);
            m_rects.push_back(f);
            if (beside) desc.setHeight(std::min(desc.height(), std::max(f.height(), 160)));
            desc.moveTop(beside ? f.top() : desc.top());
            m_desc->setGeometry(desc);
            return;
        }
        // Side by side: the number of columns that makes the pictures largest.
        const int n = int(m_rows.size());
        int bestCols = 1;
        double bestW = 0;
        for (int c = 1; c <= std::min(n, 4); ++c) {
            const int rows = (n + c - 1) / c;
            const double w = std::min((area.width() - (c - 1) * gap) / double(c), (area.height() - (rows - 1) * gap) / double(rows) * kAspect);
            if (w > bestW + 0.5) bestW = w, bestCols = c;
        }
        const int cols = bestCols, rows = (n + cols - 1) / cols;
        const int w = std::max(1, int(std::floor(bestW))), h = std::max(1, int(std::floor(bestW / kAspect)));
        const int x0 = area.x() + (area.width() - (cols * w + (cols - 1) * gap)) / 2;
        const int y0 = area.y() + (area.height() - (rows * h + (rows - 1) * gap)) / 2;
        for (int i = 0; i < n; ++i) m_rects.push_back(QRect(x0 + (i % cols) * (w + gap), y0 + (i / cols) * (h + gap), w, h));
    }
    std::vector<FormStyleWindow::Row> m_rows;
    std::vector<QRect> m_rects;
    std::vector<QImage> m_strip;
    std::vector<QRect> m_stripRects;
    int m_stripCurrent = 0;
    std::vector<QString> m_names;
    bool m_big = false;
    std::string m_current;
    QLabel* m_desc = nullptr;
};

}  // namespace

FormStyleWindow::FormStyleWindow(QWidget* parent, Hooks hooks) : QWidget(parent, kFloatAboveMain), m_hooks(std::move(hooks))
{
    floatAboveMain(this);  // stays above the main window (FloatAboveMain.h)
    setObjectName(QStringLiteral("FormStyleWindow"));
    setWindowTitle(qtr("Form language"));
    resize(1240, 820);
    if (m_hooks.previews.isEmpty()) m_hooks.previews = QStringLiteral(":/form_styles/previews");
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);

    auto* how = new QLabel(qtr("1  Click a language to see it, or tick up to 8 to compare their pictures    2  Preview on my object makes the "
                               "one chosen on the selected solid    3  Build makes it in the model"),
                           this);
    how->setObjectName(QStringLiteral("formStyleHow"));
    how->setWordWrap(true);
    how->setStyleSheet(QStringLiteral("color: palette(mid); padding: 2px 0 4px 0;"));
    root->addWidget(how);

    auto* split = new QSplitter(Qt::Horizontal, this);
    root->addWidget(split, 1);

    auto* left = new QWidget(split);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 6, 0);
    lv->setSpacing(6);
    m_search = new QLineEdit(left);
    m_search->setObjectName(QStringLiteral("formStyleSearch"));
    m_search->setPlaceholderText(qtr("Search languages, designers, sculptors, words (English or Chinese)"));
    m_search->setClearButtonEnabled(true);
    lv->addWidget(m_search);
    m_tree = new QTreeWidget(left);
    m_tree->setObjectName(QStringLiteral("formStyleTree"));
    m_tree->setHeaderHidden(true);
    m_tree->setColumnCount(1);
    m_tree->setUniformRowHeights(true);
    lv->addWidget(m_tree, 1);
    auto* tickRow = new QHBoxLayout;
    m_tickedLabel = new QLabel(left);
    m_tickedLabel->setObjectName(QStringLiteral("formStyleTicked"));
    auto* clear = new QPushButton(qtr("Untick all"), left);
    tickRow->addWidget(m_tickedLabel, 1);
    tickRow->addWidget(clear);
    lv->addLayout(tickRow);
    m_info = new QLabel(left);
    m_info->setObjectName(QStringLiteral("formStyleInfo"));
    m_info->setWordWrap(true);
    m_info->setTextFormat(Qt::RichText);
    m_info->setMinimumHeight(96);
    m_info->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_info->setStyleSheet(QStringLiteral("QLabel { background: palette(base); border-radius: 6px; padding: 8px; }"));
    lv->addWidget(m_info);
    m_build = new QPushButton(left);
    m_build->setObjectName(QStringLiteral("formStyleBuild"));
    m_build->setDefault(true);
    lv->addWidget(m_build);

    auto* right = new QWidget(split);
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(6, 0, 0, 0);
    rv->setSpacing(6);
    auto* bar = new QHBoxLayout;
    m_compareButton = new QPushButton(right);
    m_compareButton->setObjectName(QStringLiteral("formStyleCompare"));
    m_shape = new QComboBox(right);
    m_shape->setObjectName(QStringLiteral("formStyleShape"));
    m_shape->addItems({qtr("Selected object"), qtr("Long box"), qtr("Flat cylinder"), qtr("Blob"), qtr("Thick tube"), qtr("Hand-held shell (SubD base)"),
                       qtr("Vessel (SubD base)")});
    m_shape->setCurrentIndex(std::clamp(QSettings().value(QLatin1String(kShapeKey), 0).toInt(), 0, 6));
    m_shape->setToolTip(qtr("What Preview on my object and Build make the language on"));
    m_previewButton = new QPushButton(qtr("Preview on my object"), right);
    m_previewButton->setObjectName(QStringLiteral("formStylePreview"));
    m_previewButton->setToolTip(qtr("Make the language chosen on the shape chosen here (nothing is added to the model)"));
    bar->addWidget(m_compareButton);
    // Card FORMUSE: which set of ready-made pictures is shown (the same languages on other bases).
    bar->addSpacing(10);
    bar->addWidget(new QLabel(qtr("Pictures on"), right));
    m_set = std::clamp(QSettings().value(QLatin1String(kSetKey), 0).toInt(), 0, previewSetCount() - 1);
    {
        const QStringList names = {qtrAs("form preview", "Box"), qtrAs("form preview", "Tube"), qtr("Blob"), qtr("Shell base")};  // card 58E: 方体, 管
        const QStringList tips = {qtr("Each language on the long test box"), qtr("Each language on the thick tube"), qtr("Each language on the blob"),
                                  qtr("Each language on a hand-held shell made with SectionCage (a real base: its form and named loops kept)")};
        for (int i = 0; i < previewSetCount(); ++i) {
            auto* b = new QPushButton(names[i], right);
            b->setObjectName(QStringLiteral("formStyleSet%1").arg(i));
            b->setCheckable(true);
            b->setChecked(i == m_set);
            b->setToolTip(tips[i]);
            b->setStyleSheet(QStringLiteral("QPushButton { padding: 2px 8px; } QPushButton:checked { background: #2e6fd8; color: white; border-radius: 4px; }"));
            connect(b, &QPushButton::clicked, this, [this, i] { setPreviewSet(i); });
            bar->addWidget(b);
            m_setButtons.push_back(b);
        }
    }
    bar->addStretch(1);
    bar->addWidget(new QLabel(qtr("Make on"), right));
    bar->addWidget(m_shape);
    bar->addWidget(m_previewButton);
    rv->addLayout(bar);
    m_shapeText = new QLabel(right);
    m_shapeText->setObjectName(QStringLiteral("formStyleShapeText"));
    m_shapeText->setStyleSheet(QStringLiteral("color: palette(mid);"));
    m_shapeText->setWordWrap(true);
    rv->addWidget(m_shapeText);
    m_progressRow = new QWidget(right);
    m_progressRow->setObjectName(QStringLiteral("formStyleProgressRow"));
    auto* pr = new QHBoxLayout(m_progressRow);
    pr->setContentsMargins(0, 0, 0, 0);
    m_progressLabel = new QLabel(m_progressRow);
    m_progressLabel->setObjectName(QStringLiteral("formStyleProgressText"));
    m_progress = new QProgressBar(m_progressRow);
    m_progress->setObjectName(QStringLiteral("formStyleProgress"));
    m_progress->setTextVisible(false);
    m_progress->setMaximumWidth(260);
    auto* cancel = new QPushButton(qtr("Cancel"), m_progressRow);
    cancel->setObjectName(QStringLiteral("formStyleCancel"));
    pr->addWidget(m_progressLabel, 1);
    pr->addWidget(m_progress);
    pr->addWidget(cancel);
    m_progressRow->hide();
    rv->addWidget(m_progressRow);
    auto* rsplit = new QSplitter(Qt::Vertical, right);
    auto* board = new Board(rsplit);
    m_board = board;
    board->clicked = [this](const std::string& id) {
        if (!m_compare) return;
        pick(id);
    };
    board->stripClicked = [this](int set) { setPreviewSet(set); };
    m_results = new QTreeWidget(rsplit);
    m_results->setObjectName(QStringLiteral("formStyleResults"));
    m_results->setColumnCount(4);
    m_results->setHeaderLabels({qtr("Language"), qtr("style_fit"), qtr("Steps not made (gaps)"), qtr("Picture")});
    m_results->setRootIsDecorated(false);
    m_results->header()->setStretchLastSection(false);
    m_results->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_results->setColumnWidth(0, 260);
    m_results->setColumnWidth(1, 120);
    m_results->setColumnWidth(3, 200);
    rsplit->addWidget(board);
    rsplit->addWidget(m_results);
    rsplit->setStretchFactor(0, 3);
    rsplit->setStretchFactor(1, 1);
    rsplit->setSizes({560, 150});
    rv->addWidget(rsplit, 1);
    auto* foot = new QHBoxLayout;
    m_status = new QLabel(right);
    m_status->setObjectName(QStringLiteral("formStyleStatus"));
    m_status->setWordWrap(true);
    foot->addWidget(m_status, 1);
    auto* exp = new QPushButton(qtr("Export PNG..."), right);
    exp->setObjectName(QStringLiteral("formStyleExport_png"));
    exp->setToolTip(qtr("The pictures shown, side by side, as one PNG (FormStyle Sheet=a,b Export=file.svg makes them again as SVG or PDF)"));
    connect(exp, &QPushButton::clicked, this, [this] { exportPng(); });
    foot->addWidget(exp);
    rv->addLayout(foot);
    split->addWidget(left);
    split->addWidget(right);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({340, 900});

    fillTree();
    connect(m_search, &QLineEdit::textChanged, this, [this] { applyFilter(); });
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it) { ticksChanged(it); });
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this] { currentChanged(); });
    connect(m_results, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it) {
        if (it && m_compare) pick(it->data(0, kIdRole).toString().toStdString());
    });
    connect(clear, &QPushButton::clicked, this, [this] {
        m_filling = true;
        for (const std::string& id : ticked())
            if (QTreeWidgetItem* it = itemOf(id)) it->setCheckState(0, Qt::Unchecked);
        m_filling = false;
        ticksChanged(nullptr);
    });
    connect(m_build, &QPushButton::clicked, this, [this] { buildCurrent(); });
    connect(m_previewButton, &QPushButton::clicked, this, [this] { previewCurrent(); });
    connect(cancel, &QPushButton::clicked, this, [this] { cancelRun(); });
    connect(m_compareButton, &QPushButton::clicked, this, [this] { showCompare(); });
    connect(m_shape, &QComboBox::currentIndexChanged, this, [this](int i) {
        QSettings().setValue(QLatin1String(kShapeKey), i);
        refreshBoard();
    });
    currentChanged();
    refreshBoard();
}

FormStyleWindow::~FormStyleWindow()
{
    // A run under way stops at its next check (the kernel's loops look at the flag) and its answer is dropped.
    if (m_cancel) m_cancel->store(true);
    if (m_thread.joinable()) m_thread.join();
}

void FormStyleWindow::fillTree()
{
    m_filling = true;
    m_tree->clear();
    const std::vector<Entry> all = entries();
    m_count = int(all.size());
    static const char* order[] = {"hard-surface", "organic-hard-surface", "sculpture", "designer", "sculptor", "own"};
    for (const char* g : order) {
        const QString key = QString::fromLatin1(g);
        int n = 0;
        for (const Entry& e : all) n += e.group == key;
        if (!n) continue;
        QTreeWidgetItem* gi = groupItem(m_tree, groupTitle(key, n), key);
        for (const Entry& e : all) {
            if (e.group != key) continue;
            auto* it = new QTreeWidgetItem(gi, {label(e)});
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            it->setCheckState(0, Qt::Unchecked);
            it->setData(0, kIdRole, e.id);
            it->setData(0, kSearchRole, e.search);
            it->setData(0, kInfoRole, info(e));
            it->setToolTip(0, (zh() && !e.summaryZh.isEmpty() ? e.summaryZh : e.summary) + (e.people.isEmpty() ? QString() : QStringLiteral("\n") + qtr("After: %1", e.people)));
        }
        gi->sortChildren(0, Qt::AscendingOrder);
        gi->setExpanded(true);
    }
    m_filling = false;
}

QStringList FormStyleWindow::groupTitles() const
{
    QStringList out;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) out << m_tree->topLevelItem(i)->text(0);
    return out;
}

std::vector<std::string> FormStyleWindow::idsInGroup(const QString& group) const
{
    std::vector<std::string> out;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* g = m_tree->topLevelItem(i);
        if (g->data(0, kGroupRole).toString() != group) continue;
        for (int k = 0; k < g->childCount(); ++k) out.push_back(g->child(k)->data(0, kIdRole).toString().toStdString());
    }
    return out;
}

int FormStyleWindow::visibleCount() const
{
    int n = 0;
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if (!(*it)->data(0, kIdRole).toString().isEmpty() && !(*it)->isHidden()) ++n;
    return n;
}

QTreeWidgetItem* FormStyleWindow::itemOf(const std::string& id) const
{
    const QString want = QString::fromStdString(id);
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if ((*it)->data(0, kIdRole).toString() == want) return *it;
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
        if ((*it)->data(0, kIdRole).toString().isEmpty()) continue;
        if ((*it)->text(0).split(QStringLiteral("  ")).contains(want, Qt::CaseInsensitive)) return *it;
    }
    return nullptr;
}

QString FormStyleWindow::nameOf(const std::string& id) const
{
    QTreeWidgetItem* it = itemOf(id);
    return it ? it->text(0) : QString::fromStdString(id);
}

std::vector<std::string> FormStyleWindow::ticked() const
{
    std::vector<std::string> out;
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if (!(*it)->data(0, kIdRole).toString().isEmpty() && (*it)->checkState(0) == Qt::Checked)
            out.push_back((*it)->data(0, kIdRole).toString().toStdString());
    return out;
}

void FormStyleWindow::applyFilter()
{
    const QStringList words = m_search->text().toLower().split(u' ', Qt::SkipEmptyParts);
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* g = m_tree->topLevelItem(i);
        bool any = false;
        for (int k = 0; k < g->childCount(); ++k) {
            QTreeWidgetItem* it = g->child(k);
            const QString hay = it->data(0, kSearchRole).toString();
            bool show = true;
            for (const QString& w : words) show = show && hay.contains(w);
            it->setHidden(!show);
            any = any || show;
        }
        g->setHidden(!any);
        if (any && !words.isEmpty()) g->setExpanded(true);
    }
}

void FormStyleWindow::setFilter(const QString& text) { m_search->setText(text); }

void FormStyleWindow::ticksChanged(QTreeWidgetItem* item)
{
    if (m_filling) return;
    std::vector<std::string> t = ticked();
    if (item && item->checkState(0) == Qt::Checked && int(t.size()) > kMaxTicked) {
        m_filling = true;
        item->setCheckState(0, Qt::Unchecked);
        m_filling = false;
        m_status->setText(qtr("At most %1 languages side by side: untick one first.", kMaxTicked));
        return;
    }
    if (item && item->checkState(0) == Qt::Checked) m_tree->setCurrentItem(item);
    QStringList ids;
    for (const auto& s : t) ids << QString::fromStdString(s);
    QSettings().setValue(QLatin1String(kTickedKey), ids);
    m_tickedLabel->setText(qtr("%1 of %2 ticked", int(t.size()), kMaxTicked));
    // A tick compares: the ticked ones side by side.
    m_compare = true;
    refreshBoard();
}

void FormStyleWindow::currentChanged()
{
    QTreeWidgetItem* it = m_tree->currentItem();
    const bool lang = it && !it->data(0, kIdRole).toString().isEmpty();
    m_info->setText(lang ? it->data(0, kInfoRole).toString() : qtr("Click a language to read about it."));
    const QString name = lang ? it->text(0).section(QStringLiteral("  "), 0, 0) : QString();
    m_build->setText(lang ? qtr("Build \"%1\" on the selection", name) : qtr("Build on the selection"));
    m_build->setEnabled(lang && !m_running);
    m_previewButton->setEnabled(lang && !m_running);
    if (lang && !m_filling) {
        // A click shows the language big with its description (a tick, which also makes it current, compares instead:
        // ticksChanged follows).
        m_big = it->data(0, kIdRole).toString().toStdString();
        m_compare = false;
        refreshBoard();
    }
}

bool FormStyleWindow::pick(const std::string& id)
{
    QTreeWidgetItem* it = itemOf(id);
    if (!it) return false;
    if (m_tree->currentItem() != it) m_tree->setCurrentItem(it);
    m_tree->scrollToItem(it);
    m_big = it->data(0, kIdRole).toString().toStdString();
    m_compare = false;
    refreshBoard();
    return true;
}

void FormStyleWindow::showCompare()
{
    m_compare = true;
    refreshBoard();
}

void FormStyleWindow::setShape(int shape) { m_shape->setCurrentIndex(std::clamp(shape, 0, 6)); }

QString FormStyleWindow::previewSetSuffix(int set)
{
    switch (set) {
    case 1: return QStringLiteral("@tube");
    case 2: return QStringLiteral("@blob");
    case 3: return QStringLiteral("@shell");
    default: return {};
    }
}

void FormStyleWindow::setPreviewSet(int set)
{
    set = std::clamp(set, 0, previewSetCount() - 1);
    for (int i = 0; i < int(m_setButtons.size()); ++i) m_setButtons[size_t(i)]->setChecked(i == set);
    if (set == m_set) return;
    m_set = set;
    QSettings().setValue(QLatin1String(kSetKey), set);
    refreshBoard();
}

std::vector<FormStyleWindow::Row> FormStyleWindow::stripRows() const
{
    std::vector<Row> out;
    if (m_compare || m_big.empty()) return out;
    for (int i = 0; i < previewSetCount(); ++i) out.push_back(previewRow(m_big, i));
    return out;
}
int FormStyleWindow::shape() const { return m_shape->currentIndex(); }

FormStyleWindow::Row FormStyleWindow::previewRow(const std::string& id) const { return previewRow(id, m_set); }

FormStyleWindow::Row FormStyleWindow::previewRow(const std::string& id, int set) const
{
    const std::string key = id + previewSetSuffix(set).toStdString();
    if (auto it = m_previewCache.find(key); it != m_previewCache.end()) return it->second;
    Row r;
    r.id = id;
    const QString base = m_hooks.previews + u'/' + QString::fromStdString(key);
    QFile mf(base + QStringLiteral(".json"));
    pv::Meta meta;
    std::string why;
    if (!mf.open(QIODevice::ReadOnly) || !pv::readMeta(mf.readAll().toStdString(), meta, why)) {
        const bool own = dn::style::forms().originOf(id) != dn::style::Origin::Library;
        r.why = own ? qtr("Your own language has no ready-made picture: Preview on my object makes it.")
                    : qtr("No ready-made picture yet (tools/form_styles/make_previews.py makes them): Preview on my object makes it.");
        m_previewCache[key] = r;
        return r;
    }
    r.picture = QImage(base + QStringLiteral(".png"));
    r.made = meta.made && !r.picture.isNull();
    r.why = QString::fromStdString(meta.why);
    r.passed = meta.passed, r.total = meta.total, r.done = meta.done, r.steps = meta.steps;
    r.fit = QString::fromStdString(meta.fit);
    for (const auto& g : meta.gaps) r.gaps << QString::fromStdString(g);
    // A language changed since its picture was made (a test fails on it too): the picture shown, marked.
    r.stale = pv::languageHash(id) != meta.hash;
    m_previewCache[key] = r;
    return r;
}

FormStyleWindow::Row FormStyleWindow::rowFor(const std::string& id) const
{
    if (auto it = m_live.find(liveKey(id, m_shape->currentIndex()).toStdString()); it != m_live.end()) return it->second;
    return previewRow(id);
}

std::vector<FormStyleWindow::Row> FormStyleWindow::rows() const
{
    std::vector<Row> out;
    if (m_compare) {
        for (const std::string& id : ticked()) out.push_back(rowFor(id));
    } else if (!m_big.empty()) {
        out.push_back(rowFor(m_big));
    }
    return out;
}

std::vector<QRect> FormStyleWindow::pictureRects() const { return static_cast<Board*>(m_board)->rects(); }

void FormStyleWindow::refreshBoard()
{
    const std::vector<Row> rs = rows();
    std::vector<QString> names;
    for (const Row& r : rs) names.push_back(nameOf(r.id));
    QString desc;
    if (!m_compare && !rs.empty()) {
        const Row& r = rs.front();
        QTreeWidgetItem* it = itemOf(r.id);
        desc = it ? it->data(0, kInfoRole).toString() : QString::fromStdString(r.id).toHtmlEscaped();
        desc += QStringLiteral("<br><br>");
        if (r.made) {
            const bool all = r.total > 0 && r.passed == r.total;
            desc += QStringLiteral("<span style='color:%1'><b>%2</b></span>")
                        .arg(all ? QStringLiteral("#1e823c") : QStringLiteral("#be2828"),
                             r.total > 0 ? qtr("style_fit: %1 %2 of %3", all ? qtr("pass") : qtr("fail"), r.passed, r.total) : qtr("no criteria"));
            desc += QStringLiteral("<br>") + qtr("%1 of %2 steps made", r.done, r.steps).toHtmlEscaped();
            for (const QString& g : r.gaps) desc += QStringLiteral("<br><span style='color:#a33'>%1</span>").arg(g.toHtmlEscaped());
        }
        desc += QStringLiteral("<br><br><span style='color:#888'>%1</span>")
                    .arg((r.live ? qtr("Made just now on %1.", r.on)
                          : m_set == 3 ? qtr("Ready-made picture on a hand-held shell made with SectionCage (a real base): the base first, the language on it "
                                             "keeps its form and named loops; the strip below shows the same language on the other bases.")
                          : m_set > 0 ? qtr("Ready-made picture on a test shape; the strip below shows the same language on the other bases.")
                          : r.stale   ? qtr("Ready-made picture on the long test box, older than the language (make_previews.py makes it again).")
                                      : qtr("Ready-made picture on the long test box (120 x 40 x 24 mm).")).toHtmlEscaped());
    }
    {
        std::vector<QImage> strip;
        for (const Row& r : stripRows()) strip.push_back(r.picture);
        static_cast<Board*>(m_board)->setStrip(strip, m_set);
    }
    static_cast<Board*>(m_board)->set(rs, !m_compare, desc, m_big, names);
    const int n = int(ticked().size());
    m_compareButton->setText(qtr("Compare the ticked (%1)", n));
    m_compareButton->setEnabled(n > 0 && !m_compare);
    m_shapeText->setText(m_compare ? qtr("The ready-made pictures, each language on the base chosen above (box, tube, blob, or a SectionCage shell base): nothing is made until you preview or build.")
                                   : qtr("Click Preview on my object to make it on the shape chosen; Build makes it in the model."));
    showResults();
    if (!m_running) {
        if (m_compare && n == 0) m_status->setText(qtr("Tick one or more languages on the left to compare them."));
        else if (m_compare) m_status->setText(qtr("%1 languages side by side, from their ready-made pictures (nothing is added to the model until you build)", n));
    }
}

void FormStyleWindow::showResults()
{
    m_results->clear();
    for (const Row& r : rows()) {
        auto* it = new QTreeWidgetItem(m_results);
        it->setText(0, nameOf(r.id));
        it->setData(0, kIdRole, QString::fromStdString(r.id));
        it->setText(3, r.live ? qtr("made just now") : r.picture.isNull() ? qtr("none") : r.stale ? qtr("ready-made, out of date") : qtr("ready-made"));
        if (!r.made) {
            it->setText(1, qtr("not made"));
            it->setText(2, r.why);
            it->setForeground(1, QColor(190, 40, 40));
            continue;
        }
        const bool all = r.total > 0 && r.passed == r.total;
        it->setText(1, r.total > 0 ? qtr("%1 %2 of %3", all ? qtr("pass") : qtr("fail"), r.passed, r.total) : qtr("no criteria"));
        it->setForeground(1, all ? QColor(30, 130, 60) : QColor(190, 40, 40));
        it->setToolTip(1, r.fit);
        it->setText(2, r.gaps.isEmpty() ? qtr("none (%1 of %2 steps)", r.done, r.steps) : r.gaps.join(QStringLiteral("; ")));
        it->setToolTip(2, r.gaps.join(QStringLiteral("\n")));
    }
}

QString FormStyleWindow::status() const { return m_status->text(); }
QString FormStyleWindow::progressText() const { return m_progressLabel->text(); }

void FormStyleWindow::buildCurrent() { startRun(true); }
void FormStyleWindow::previewCurrent() { startRun(false); }

void FormStyleWindow::startRun(bool build)
{
    QTreeWidgetItem* it = m_tree->currentItem();
    if (m_running || !it || it->data(0, kIdRole).toString().isEmpty() || !m_hooks.target) return;
    const std::string id = it->data(0, kIdRole).toString().toStdString();
    const int shape = m_shape->currentIndex();
    const Target t = m_hooks.target(shape);
    if (!t.shape) {
        m_status->setText(t.why.isEmpty() ? qtr("Nothing to make it on: select a solid, or choose a test shape.") : t.why);
        return;
    }
    if (m_thread.joinable()) m_thread.join();  // the run before, finished
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    m_running = true;
    m_runId = id;
    const int gen = ++m_runGeneration;
    m_progress->setRange(0, 0);  // busy until the first step is said
    m_progressLabel->setText(qtr("Making %1 on %2...", nameOf(id), t.what));
    m_progressRow->show();
    m_build->setEnabled(false);
    m_previewButton->setEnabled(false);
    m_status->setText(build ? qtr("Building %1: the model changes when it is done (Cancel leaves it as it is).", nameOf(id))
                            : qtr("Making %1 on %2 (nothing is added to the model).", nameOf(id), t.what));
    // Show the language big while it is made: its picture until the run's comes.
    m_big = id;
    m_compare = false;
    refreshBoard();
    auto cancel = m_cancel;
    m_thread = std::thread([this, id, t, build, shape, gen, cancel] {
        const auto t0 = std::chrono::steady_clock::now();
        auto progress = [this, gen](int step, int steps, const std::string& op) {
            QMetaObject::invokeMethod(
                this,
                [this, gen, step, steps, op] {
                    if (gen != m_runGeneration || !m_running) return;
                    m_progress->setRange(0, steps);
                    m_progress->setValue(step - 1);
                    m_progressLabel->setText(qtr("%1: step %2 of %3, %4...", nameOf(m_runId), step, steps, QString::fromStdString(op)));
                },
                Qt::QueuedConnection);
        };
        // The command's own time, as the ready-made pictures had (the window answers all the while).
        auto run = std::make_shared<dn::form::LanguageRun>(dn::form::runLanguage(*t.shape, id, t.tol, pv::kStepSeconds, pv::kRunSeconds, cancel.get(), progress,
                                                                                 t.loops.empty() ? nullptr : &t.loops, -1, t.cageSpec));
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        // Its tile drawn here too (the hidden lines of a curved result take a while): the window only paints it.
        auto sheet = std::make_shared<dn::DiagramSheet>();
        if (run->ok && run->result && !cancel->load()) *sheet = dn::buildDiagram(pv::previewRequest(*run));
        QMetaObject::invokeMethod(this, [this, gen, build, shape, t, run, sheet, seconds] { runFinished(gen, build, shape, t, run, sheet, seconds); },
                                  Qt::QueuedConnection);
    });
}

void FormStyleWindow::cancelRun()
{
    if (!m_running) return;
    if (m_cancel) m_cancel->store(true);
    // The window answers at once; the run's thread stops at its next check and its answer is dropped.
    ++m_runGeneration;
    m_running = false;
    m_progressRow->hide();
    m_status->setText(qtr("Cancelled: nothing was added to the model."));
    currentChanged();
}

void FormStyleWindow::runFinished(int generation, bool build, int shape, const Target& target, std::shared_ptr<dn::form::LanguageRun> run,
                                  std::shared_ptr<dn::DiagramSheet> sheet, double seconds)
{
    if (generation != m_runGeneration) return;  // cancelled
    m_running = false;
    m_progressRow->hide();
    const std::string id = m_runId;
    if (!run->ok || !run->result) {
        m_status->setText(qtr("%1 was not made: %2", nameOf(id), QString::fromStdString(run->why)));
        currentChanged();
        return;
    }
    // The run's picture: the same tile the ready-made pictures are.
    Row r;
    r.id = id;
    r.made = true;
    r.live = true;
    r.on = target.what;
    r.passed = run->fit.passed, r.total = run->fit.total();
    r.fit = QString::fromStdString(run->fit.text());
    for (const auto& g : run->gaps) r.gaps << QString::fromStdString(g);
    r.done = run->done, r.steps = run->steps;
    if (sheet && !sheet->tiles.empty()) r.picture = diagramImage(*sheet, pv::kPreviewScale);
    m_live[liveKey(id, shape).toStdString()] = r;
    QString msg;
    if (build && m_hooks.apply) msg = m_hooks.apply(id, shape, target, *run);
    else msg = qtr("%1 made on %2 in %3 s (nothing was added to the model).", nameOf(id), target.what, QString::number(seconds, 'f', 1));
    m_big = id;
    m_compare = false;
    currentChanged();
    refreshBoard();
    m_status->setText(msg);
}

void FormStyleWindow::changeEvent(QEvent* e) { QWidget::changeEvent(e); }

void FormStyleWindow::showLanguages(const std::vector<std::string>& ids)
{
    std::vector<std::string> want = ids;
    if (want.empty())
        for (const QString& s : QSettings().value(QLatin1String(kTickedKey)).toStringList()) want.push_back(s.toStdString());
    if (want.empty()) want = dn::form::defaultSheetLanguages();
    m_filling = true;
    for (const std::string& id : ticked())
        if (QTreeWidgetItem* it = itemOf(id)) it->setCheckState(0, Qt::Unchecked);
    QTreeWidgetItem* first = nullptr;
    int n = 0;
    for (const std::string& id : want) {
        QTreeWidgetItem* it = itemOf(id);
        if (!it || n >= kMaxTicked || it->checkState(0) == Qt::Checked) continue;
        it->setCheckState(0, Qt::Checked);
        for (QTreeWidgetItem* p = it->parent(); p; p = p->parent()) p->setExpanded(true);
        if (!first) first = it;
        ++n;
    }
    // The one picked follows the ticks (Build names it): the first ticked unless the picked one is among them.
    if (first && (!m_tree->currentItem() || m_tree->currentItem()->checkState(0) != Qt::Checked)) m_tree->setCurrentItem(first);
    m_filling = false;
    currentChanged();
    m_tickedLabel->setText(qtr("%1 of %2 ticked", n, kMaxTicked));
    if (!ids.empty()) {
        QStringList s;
        for (const auto& id : ticked()) s << QString::fromStdString(id);
        QSettings().setValue(QLatin1String(kTickedKey), s);
    }
    // A language written since (write_style): its picture read again.
    m_previewCache.clear();
    m_compare = true;
    refreshBoard();
}

void FormStyleWindow::exportPng()
{
    const std::vector<Row> rs = rows();
    std::vector<const Row*> shown;
    for (const Row& r : rs)
        if (!r.picture.isNull()) shown.push_back(&r);
    if (shown.empty()) return;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QString path = QFileDialog::getSaveFileName(this, qtr("Export"), dir + QStringLiteral("/form-languages.png"), qtr("PNG picture (*.png)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) != 0) path += QStringLiteral(".png");
    const int cols = std::min<int>(4, int(shown.size())), rowsN = int((shown.size() + size_t(cols) - 1) / size_t(cols));
    const QSize tile = shown.front()->picture.size();
    QImage sheet(cols * tile.width(), rowsN * tile.height(), QImage::Format_RGB32);
    sheet.fill(Qt::white);
    QPainter p(&sheet);
    for (size_t i = 0; i < shown.size(); ++i)
        p.drawImage(QRect(int(i % size_t(cols)) * tile.width(), int(i / size_t(cols)) * tile.height(), tile.width(), tile.height()), shown[i]->picture);
    p.end();
    m_status->setText(sheet.save(path) ? qtr("Written to %1", path) : qtr("%1 was not written: %2", QFileInfo(path).fileName(), qtr("the file could not be written")));
}
