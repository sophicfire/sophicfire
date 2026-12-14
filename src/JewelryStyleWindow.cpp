// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66A: the Jewelry window (JewelryStyleWindow.h).
#include "JewelryStyleWindow.h"

#include <QComboBox>
#include <QFile>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSplitter>
#include <QStandardItemModel>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <set>

#include "FloatAboveMain.h"
#include "JewelrySheetPaint.h"
#include "Language.h"
#include "core/JewelryPreviews.h"
#include "core/JewelryReady.h"  // card 66E
#include "core/JewelryStyle.h"
#include "core/JewelryStyleLibrary.h"

namespace jw = dn::jewelry;
namespace pv = dn::jewelry::previews;

namespace {

constexpr int kMaxTicked = 8;
constexpr int kIdRole = Qt::UserRole;
constexpr int kSearchRole = Qt::UserRole + 1;
constexpr int kInfoRole = Qt::UserRole + 2;

bool zh() { return dn::currentLanguage() == u"zh_CN"; }

struct Entry {
    QString id, name, nameZh, kind, group, period, region, summary, summaryZh, search;
    QStringList features, featuresZh, differs;
    QStringList typical, materials;  // card 66D
};

std::vector<Entry> entries()
{
    std::vector<Entry> out;
    for (const std::string& sid : jw::styleLibrary().libraryIds()) {
        const QJsonObject o = QJsonDocument::fromJson(QByteArray::fromStdString(jw::styleLibrary().libraryText(sid))).object();
        const QJsonObject a = o.value(QStringLiteral("about")).toObject();
        Entry e;
        e.id = QString::fromStdString(sid);
        e.name = a.value(QStringLiteral("name")).toString(e.id);
        e.nameZh = a.value(QStringLiteral("name_zh")).toString();
        e.kind = a.value(QStringLiteral("kind")).toString();
        e.group = a.value(QStringLiteral("group")).toString();
        e.period = a.value(QStringLiteral("period")).toString();
        e.region = a.value(QStringLiteral("region")).toString();
        e.summary = a.value(QStringLiteral("summary")).toString();
        e.summaryZh = a.value(QStringLiteral("summary_zh")).toString();
        for (const auto& v : a.value(QStringLiteral("features")).toArray()) e.features << v.toString();
        for (const auto& v : a.value(QStringLiteral("features_zh")).toArray()) e.featuresZh << v.toString();
        for (const auto& v : a.value(QStringLiteral("differs_from")).toArray()) e.differs << v.toString();
        // Card 66D: the Chinese lines when there are, and the typical pieces and materials.
        auto list = [&](const char* key) {
            QStringList l;
            const QString k = QLatin1String(key);
            for (const auto& v : a.value(zh() && a.contains(k + QStringLiteral("_zh")) ? k + QStringLiteral("_zh") : k).toArray()) l << v.toString();
            return l;
        };
        if (zh() && a.contains(QStringLiteral("differs_from_zh"))) e.differs = list("differs_from");
        e.typical = list("typical");
        e.materials = list("materials");
        QStringList words{e.id, e.name, e.nameZh, e.period, e.region, e.kind, e.group};
        for (const char* key : {"aliases", "keywords", "references"})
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

QString groupTitle(const QString& g)
{
    if (g == u"ring-types") return qtr("Types: rings");
    if (g == u"other-types") return qtr("Types: pendants, earrings, bangles");
    if (g == u"periods") return qtr("Styles: periods");
    if (g == u"techniques") return qtr("Styles: techniques");
    // Card 66D: the style library's other groups.
    if (g == u"modern") return qtr("Styles: modern");
    if (g == u"designers") return qtr("Styles: designers (references only)");
    if (g == u"china") return qtr("Styles: Chinese crafts");
    if (g == u"world") return qtr("Styles: India, Japan, the Andes, West Africa");
    return g;
}

QString pieceTitle(const std::string& p)
{
    if (p == "ring") return qtr("ring");
    if (p == "pendant") return qtr("pendant");
    if (p == "earrings") return qtr("earrings");
    if (p == "bangle") return qtr("bangle");
    return QString::fromStdString(p);
}

// A ready-made picture and what its JSON says, read once from the resources.
struct Ready {
    QImage image;
    pv::Meta meta;
    bool ok = false;
};

const Ready& readyOf(const std::string& id)
{
    static std::map<std::string, Ready> cache;
    auto it = cache.find(id);
    if (it != cache.end()) return it->second;
    Ready r;
    const QString base = QStringLiteral(":/jewelry_styles/previews/") + QString::fromStdString(id);
    QFile f(base + QStringLiteral(".json"));
    std::string why;
    if (f.open(QIODevice::ReadOnly) && pv::readMeta(f.readAll().toStdString(), r.meta, why)) {
        r.image = QImage(base + QStringLiteral(".png"));
        r.ok = !r.image.isNull();
    }
    return cache[id] = std::move(r);
}

QString weightLine(const pv::PieceFit& f)
{
    QString s = qtr("%1 g", QString::number(f.grams, 'f', 1));
    if (f.stones == 1) s += qtr(", 1 stone, %1 ct", QString::number(f.carats, 'f', 2));
    else if (f.stones > 1) s += qtr(", %1 stones, %2 ct", f.stones, QString::number(f.carats, 'f', 2));
    return s;
}

}  // namespace

JewelryStyleWindow::JewelryStyleWindow(QWidget* parent, Hooks hooks) : QWidget(parent, kFloatAboveMain), m_hooks(std::move(hooks))
{
    floatAboveMain(this);  // stays above the main window (FloatAboveMain.h)
    setObjectName(QStringLiteral("JewelryStyleWindow"));
    setWindowTitle(qtr("Jewelry"));
    resize(1240, 800);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);
    auto* how = new QLabel(qtr("1  Tick types and styles on the left, up to 8: their ready-made pictures show at once    2  Pick one: "
                               "read how it differs, its weight and carats; Preview it on the selected ring    3  Build in the model"),
                           this);
    how->setObjectName(QStringLiteral("jewelryHow"));
    how->setWordWrap(true);
    how->setStyleSheet(QStringLiteral("color: palette(mid); padding: 2px 0 4px 0;"));
    root->addWidget(how);

    auto* split = new QSplitter(Qt::Horizontal, this);
    root->addWidget(split, 1);

    // Left: the types and styles.
    auto* left = new QWidget(split);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 6, 0);
    lv->setSpacing(6);
    m_search = new QLineEdit(left);
    m_search->setObjectName(QStringLiteral("jewelrySearch"));
    m_search->setPlaceholderText(qtr("Search types, styles, periods, techniques (English or Chinese)"));
    m_search->setClearButtonEnabled(true);
    lv->addWidget(m_search);
    m_tree = new QTreeWidget(left);
    m_tree->setObjectName(QStringLiteral("jewelryTree"));
    m_tree->setHeaderHidden(true);
    m_tree->setColumnCount(1);
    m_tree->setUniformRowHeights(true);
    lv->addWidget(m_tree, 3);
    auto* tickRow = new QHBoxLayout;
    m_tickedLabel = new QLabel(left);
    m_tickedLabel->setObjectName(QStringLiteral("jewelryTicked"));
    auto* clear = new QPushButton(qtr("Untick all"), left);
    tickRow->addWidget(m_tickedLabel, 1);
    tickRow->addWidget(clear);
    lv->addLayout(tickRow);
    // The picked one's words and numbers, in a scroll area of their own so the list keeps its room.
    auto* infoScroll = new QScrollArea(left);
    infoScroll->setWidgetResizable(true);
    infoScroll->setFrameShape(QFrame::NoFrame);
    auto* infoBox = new QWidget(infoScroll);
    auto* iv = new QVBoxLayout(infoBox);
    iv->setContentsMargins(0, 0, 0, 0);
    iv->setSpacing(6);
    m_info = new QLabel(infoBox);
    m_info->setObjectName(QStringLiteral("jewelryInfo"));
    m_info->setWordWrap(true);
    m_info->setTextFormat(Qt::RichText);
    m_info->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_info->setStyleSheet(QStringLiteral("QLabel { background: palette(base); border-radius: 6px; padding: 8px; }"));
    iv->addWidget(m_info);
    m_checks = new QLabel(infoBox);
    m_checks->setObjectName(QStringLiteral("jewelryChecks"));
    m_checks->setWordWrap(true);
    m_checks->setTextFormat(Qt::RichText);
    m_checks->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_checks->setStyleSheet(QStringLiteral("QLabel { background: palette(base); border-radius: 6px; padding: 8px; }"));
    iv->addWidget(m_checks);
    iv->addStretch(1);
    infoScroll->setWidget(infoBox);
    lv->addWidget(infoScroll, 2);
    auto* pieceRow = new QHBoxLayout;
    pieceRow->addWidget(new QLabel(qtr("Piece:"), left));
    m_piece = new QComboBox(left);
    m_piece->setObjectName(QStringLiteral("jewelryPiece"));
    for (const std::string& p : jw::pieceNames()) m_piece->addItem(pieceTitle(p), QString::fromStdString(p));
    m_piece->setToolTip(qtr("The test piece Build in the model makes (a type is made on its own piece)"));
    pieceRow->addWidget(m_piece, 1);
    lv->addLayout(pieceRow);
    m_previewButton = new QPushButton(left);
    m_previewButton->setObjectName(QStringLiteral("jewelryPreview"));
    lv->addWidget(m_previewButton);
    m_build = new QPushButton(left);
    m_build->setObjectName(QStringLiteral("jewelryBuild"));
    m_build->setDefault(true);
    lv->addWidget(m_build);

    // Right: the comparison.
    auto* right = new QWidget(split);
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(6, 0, 0, 0);
    rv->setSpacing(6);
    auto* about = new QLabel(qtr("Ready-made pictures: a style on the four test pieces (a US 7 ring with a 6.5 mm centre, a 20 mm pendant, a pair of "
                                 "12 mm earrings, a 60 mm bangle), a type on its own piece from two sides. Nothing is built to browse."),
                             right);
    about->setObjectName(QStringLiteral("jewelryAbout"));
    about->setWordWrap(true);
    about->setStyleSheet(QStringLiteral("color: palette(mid);"));
    rv->addWidget(about);
    m_progressRow = new QWidget(right);
    m_progressRow->setObjectName(QStringLiteral("jewelryProgress"));
    auto* pr = new QHBoxLayout(m_progressRow);
    pr->setContentsMargins(0, 0, 0, 0);
    m_progress = new QProgressBar(m_progressRow);
    m_progress->setRange(0, 0);
    m_progress->setMaximumWidth(220);
    m_progressLabel = new QLabel(m_progressRow);
    auto* cancel = new QPushButton(qtr("Cancel"), m_progressRow);
    cancel->setObjectName(QStringLiteral("jewelryCancel"));
    pr->addWidget(m_progress);
    pr->addWidget(m_progressLabel, 1);
    pr->addWidget(cancel);
    m_progressRow->hide();
    rv->addWidget(m_progressRow);
    m_scroll = new QScrollArea(right);
    m_scroll->setObjectName(QStringLiteral("jewelryBoardScroll"));
    m_scroll->setAlignment(Qt::AlignCenter);
    m_scroll->setStyleSheet(QStringLiteral("QScrollArea { background: #f4f4f2; border: none; }"));
    m_picture = new QLabel(m_scroll);
    m_picture->setObjectName(QStringLiteral("jewelryBoard"));
    m_picture->setAlignment(Qt::AlignCenter);
    m_scroll->setWidget(m_picture);
    m_scroll->setWidgetResizable(true);
    rv->addWidget(m_scroll, 1);
    m_status = new QLabel(right);
    m_status->setObjectName(QStringLiteral("jewelryStatus"));
    m_status->setWordWrap(true);
    rv->addWidget(m_status);
    split->addWidget(left);
    split->addWidget(right);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({340, 900});

    fillTree();
    connect(m_search, &QLineEdit::textChanged, this, [this] { applyFilter(); });
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it) { ticksChanged(it); });
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this] { currentChanged(); });
    connect(clear, &QPushButton::clicked, this, [this] {
        m_filling = true;
        for (const std::string& id : ticked())
            if (QTreeWidgetItem* it = itemOf(id)) it->setCheckState(0, Qt::Unchecked);
        m_filling = false;
        ticksChanged(nullptr);
    });
    connect(m_build, &QPushButton::clicked, this, [this] { buildCurrent(); });
    connect(m_previewButton, &QPushButton::clicked, this, [this] { previewCurrent(); });
    connect(cancel, &QPushButton::clicked, this, [this] { cancelPreview(); });
    connect(m_piece, &QComboBox::currentIndexChanged, this, [this](int) { currentChanged(); });
    currentChanged();
}

JewelryStyleWindow::~JewelryStyleWindow()
{
    if (m_cancel) m_cancel->store(true);
    if (m_thread.joinable()) m_thread.join();
    if (m_checkCancel) m_checkCancel->store(true);
    if (m_checkThread.joinable()) m_checkThread.join();
}

void JewelryStyleWindow::fillTree()
{
    m_filling = true;
    m_tree->clear();
    std::map<QString, QTreeWidgetItem*> groups;
    m_count = 0;
    std::vector<Entry> all = entries();
    // Groups in the library's order of first mention; entries by name inside.
    std::vector<QString> order;
    for (const std::string& g : jw::styleGroups()) order.push_back(QString::fromStdString(g));
    std::sort(all.begin(), all.end(), [](const Entry& a, const Entry& b) { return a.name.toLower() < b.name.toLower(); });
    for (const QString& g : order) {
        auto* gi = new QTreeWidgetItem(m_tree, {groupTitle(g)});
        QFont f = gi->font(0);
        f.setBold(true);
        gi->setFont(0, f);
        gi->setFlags(Qt::ItemIsEnabled);
        gi->setExpanded(true);
        groups[g] = gi;
    }
    for (const Entry& e : all) {
        QTreeWidgetItem* parent = groups.count(e.group) ? groups[e.group] : nullptr;
        if (!parent) {
            parent = new QTreeWidgetItem(m_tree, {groupTitle(e.group.isEmpty() ? QStringLiteral("other") : e.group)});
            parent->setFlags(Qt::ItemIsEnabled);
            groups[e.group] = parent;
        }
        auto* it = new QTreeWidgetItem(parent, {label(e)});
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        it->setCheckState(0, Qt::Unchecked);
        it->setData(0, kIdRole, e.id);
        it->setData(0, kSearchRole, e.search);
        // What the window says of it: its summary, its signature features, how it differs from its near relatives.
        QStringList where;
        if (!e.period.isEmpty()) where << e.period;
        if (!e.region.isEmpty()) where << e.region;
        where << (e.kind == u"type" ? qtr("type") : qtr("style"));
        QString html = QStringLiteral("<b>%1</b><br><span style='color:#888'>%2</span><br>%3")
                           .arg(label(e).toHtmlEscaped(), where.join(QStringLiteral(" · ")).toHtmlEscaped(),
                                (zh() && !e.summaryZh.isEmpty() ? e.summaryZh : e.summary).toHtmlEscaped());
        const QStringList& feats = zh() && !e.featuresZh.isEmpty() ? e.featuresZh : e.features;
        if (!feats.isEmpty()) {
            html += QStringLiteral("<ul style='margin:4px 0 0 -18px'>");
            for (const QString& f : feats) html += QStringLiteral("<li>%1</li>").arg(f.toHtmlEscaped());
            html += QStringLiteral("</ul>");
        }
        if (!e.differs.isEmpty()) html += QStringLiteral("<span style='color:#666'>%1</span>").arg(e.differs.join(QStringLiteral("<br>")).toHtmlEscaped().replace(QStringLiteral("&lt;br&gt;"), QStringLiteral("<br>")));
        // Card 66D: what it is typically made as, and in what.
        for (const auto& [title, lines] : {std::pair{qtr("Typical pieces"), e.typical}, std::pair{qtr("Materials"), e.materials}})
            if (!lines.isEmpty()) html += QStringLiteral("<br><b>%1</b>: %2").arg(title.toHtmlEscaped(), lines.join(QStringLiteral("; ")).toHtmlEscaped());
        it->setData(0, kInfoRole, html);
        ++m_count;
    }
    m_filling = false;
}

std::vector<std::string> JewelryStyleWindow::ticked() const
{
    std::vector<std::string> out;
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem* gi = m_tree->topLevelItem(g);
        for (int i = 0; i < gi->childCount(); ++i)
            if (gi->child(i)->checkState(0) == Qt::Checked) out.push_back(gi->child(i)->data(0, kIdRole).toString().toStdString());
    }
    return out;
}

QTreeWidgetItem* JewelryStyleWindow::itemOf(const std::string& idOrName) const
{
    std::string id = idOrName;
    if (jw::styleLibrary().written(id) == nullptr) id = jw::styleLibrary().idByName(idOrName);
    const QString q = QString::fromStdString(id);
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem* gi = m_tree->topLevelItem(g);
        for (int i = 0; i < gi->childCount(); ++i)
            if (gi->child(i)->data(0, kIdRole).toString() == q) return gi->child(i);
    }
    return nullptr;
}

QString JewelryStyleWindow::nameOf(const std::string& id) const
{
    if (QTreeWidgetItem* it = itemOf(id)) return it->text(0);
    return QString::fromStdString(id);
}

void JewelryStyleWindow::applyFilter()
{
    const QStringList words = m_search->text().toLower().split(u' ', Qt::SkipEmptyParts);
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem* gi = m_tree->topLevelItem(g);
        bool any = false;
        for (int i = 0; i < gi->childCount(); ++i) {
            const QString hay = gi->child(i)->data(0, kSearchRole).toString();
            bool show = true;
            for (const QString& w : words) show = show && hay.contains(w);
            gi->child(i)->setHidden(!show);
            any = any || show;
        }
        gi->setHidden(!any);
    }
}

void JewelryStyleWindow::setFilter(const QString& text) { m_search->setText(text); }

void JewelryStyleWindow::ticksChanged(QTreeWidgetItem* item)
{
    if (m_filling) return;
    const std::vector<std::string> t = ticked();
    if (item && item->checkState(0) == Qt::Checked && int(t.size()) > kMaxTicked) {
        m_filling = true;
        item->setCheckState(0, Qt::Unchecked);
        m_filling = false;
        m_status->setText(qtr("At most %1 side by side: untick one first.", kMaxTicked));
        return;
    }
    if (item && item->checkState(0) == Qt::Checked) m_tree->setCurrentItem(item);
    QStringList ids;
    for (const auto& s : t) ids << QString::fromStdString(s);
    QSettings().setValue(QStringLiteral("jewelryStyles/ticked"), ids);
    m_tickedLabel->setText(qtr("%1 of %2 ticked", int(t.size()), kMaxTicked));
    refreshBoard();
}

std::string JewelryStyleWindow::currentId() const
{
    QTreeWidgetItem* it = m_tree ? m_tree->currentItem() : nullptr;
    return it ? it->data(0, kIdRole).toString().toStdString() : std::string();
}

void JewelryStyleWindow::currentChanged()
{
    QTreeWidgetItem* it = m_tree->currentItem();
    const std::string id = currentId();
    const bool any = !id.empty();
    m_info->setText(any ? it->data(0, kInfoRole).toString() : qtr("Click a type or style to read about it."));
    // A type is made on its own piece: the piece list follows it.
    std::vector<std::string> on = jw::pieceNames();
    if (any) {
        jw::Json st;
        std::string why;
        if (jw::styleLibrary().resolve(id, st, why)) on = jw::piecesOf(st);
    }
    {
        const QSignalBlocker block(m_piece);
        for (int i = 0; i < m_piece->count(); ++i) {
            const bool ok = std::find(on.begin(), on.end(), m_piece->itemData(i).toString().toStdString()) != on.end();
            if (auto* model = qobject_cast<QStandardItemModel*>(m_piece->model()))
                if (QStandardItem* si = model->item(i)) si->setEnabled(ok);
        }
        if (std::find(on.begin(), on.end(), piece()) == on.end()) m_piece->setCurrentIndex(m_piece->findData(QString::fromStdString(on.front())));
    }
    // Weight, carats and the criteria on each piece (from the ready-made picture's record), and the production checks'
    // place (card 66E).
    QString checks;
    if (any) {
        const Ready& r = readyOf(id);
        checks = QStringLiteral("<b>%1</b>").arg(qtr("Weight, stones and criteria").toHtmlEscaped());
        if (r.ok) {
            checks += QStringLiteral("<table cellspacing='0' cellpadding='1'>");
            for (const pv::PieceFit& f : r.meta.pieces)
                checks += QStringLiteral("<tr><td>%1&nbsp;&nbsp;</td><td>%2&nbsp;&nbsp;</td><td style='color:%4'>%3</td></tr>")
                              .arg(pieceTitle(f.piece).toHtmlEscaped(), weightLine(f).toHtmlEscaped(), qtr("%1 of %2 criteria", f.passed, f.total).toHtmlEscaped(),
                                   f.passed == f.total ? QStringLiteral("#2f6f3e") : QStringLiteral("#9a3412"));
            checks += QStringLiteral("</table>");
            if (!r.meta.metal.empty()) checks += QStringLiteral("<span style='color:#888'>%1</span><br>").arg(qtr("in %1", QString::fromStdString(r.meta.metal)).toHtmlEscaped());
        } else {
            checks += QStringLiteral("<br>") + qtr("No ready-made record yet (tools/jewelry_styles/make_previews.py makes it).").toHtmlEscaped();
        }
        // Card 66E: check jewelry_ready (casting) on the piece shown; worked out once on a thread, then kept.
        const QString ready = readyText(id, piece());
        if (!ready.isEmpty()) {
            checks += ready;
        } else {
            checks += QStringLiteral("<b>%1</b><br><span style='color:#888'>%2</span>")
                          .arg(qtr("Production checks").toHtmlEscaped(), qtr("Checking walls, prongs, stones, the band and sprues for casting (card 66E)...").toHtmlEscaped());
            startReadyCheck(id, piece());
        }
    }
    m_checks->setText(checks);
    m_checks->setVisible(any);
    const QString name = any ? it->text(0).section(QStringLiteral("  "), 0, 0) : QString();
    m_build->setEnabled(any && !m_running);
    m_build->setText(any ? qtr("Build \"%1\" in the model (%2)", name, pieceTitle(piece())) : qtr("Build in the model"));
    const bool ringOk = std::find(on.begin(), on.end(), std::string("ring")) != on.end();
    m_previewButton->setEnabled(any && ringOk && !m_running);
    m_previewButton->setText(any ? qtr("Preview \"%1\" on the selected ring", name) : qtr("Preview on the selected ring"));
}

bool JewelryStyleWindow::pick(const std::string& id)
{
    QTreeWidgetItem* it = itemOf(id);
    if (!it) return false;
    m_tree->setCurrentItem(it);
    m_tree->scrollToItem(it);
    return true;
}

void JewelryStyleWindow::setPiece(const std::string& p)
{
    const int i = m_piece->findData(QString::fromStdString(p));
    if (i >= 0) m_piece->setCurrentIndex(i);
}

std::string JewelryStyleWindow::piece() const { return m_piece->currentData().toString().toStdString(); }

void JewelryStyleWindow::buildCurrent()
{
    const std::string id = currentId();
    if (id.empty() || m_running || !m_hooks.build) return;
    m_status->setText(m_hooks.build(id, piece()));
}

void JewelryStyleWindow::showEntries(const std::vector<std::string>& ids)
{
    std::vector<std::string> want = ids;
    if (want.empty())
        for (const QString& s : QSettings().value(QStringLiteral("jewelryStyles/ticked")).toStringList()) want.push_back(s.toStdString());
    if (want.empty()) want = {"art-deco", "edwardian", "retro", "art-nouveau"};
    m_filling = true;
    for (const std::string& id : ticked())
        if (QTreeWidgetItem* it = itemOf(id)) it->setCheckState(0, Qt::Unchecked);
    QTreeWidgetItem* first = nullptr;
    int n = 0;
    for (const std::string& id : want) {
        QTreeWidgetItem* it = itemOf(id);
        if (!it || n >= kMaxTicked) continue;
        it->setCheckState(0, Qt::Checked);
        if (it->parent()) it->parent()->setExpanded(true);
        if (!first) first = it;
        ++n;
    }
    m_filling = false;
    if (first && !m_tree->currentItem()) m_tree->setCurrentItem(first);
    m_tickedLabel->setText(qtr("%1 of %2 ticked", n, kMaxTicked));
    QStringList saved;
    for (const auto& id : ticked()) saved << QString::fromStdString(id);
    QSettings().setValue(QStringLiteral("jewelryStyles/ticked"), saved);
    refreshBoard();
}

JewelryStyleWindow::Picture JewelryStyleWindow::pictureOf(const std::string& id) const
{
    if (auto it = m_live.find(id); it != m_live.end()) return it->second;
    Picture p;
    const Ready& r = readyOf(id);
    if (!r.ok) {
        p.kind = QStringLiteral("none");
        p.note = qtr("No ready-made picture yet (tools/jewelry_styles/make_previews.py)");
        return p;
    }
    p.image = r.image;
    p.fit = r.meta.total ? qtr("%1 of %2 criteria", r.meta.passed, r.meta.total) : QString();
    if (!r.meta.pieces.empty()) p.weight = pieceTitle(r.meta.pieces.front().piece) + QStringLiteral(" ") + weightLine(r.meta.pieces.front());
    p.kind = pv::entryHash(id) == r.meta.hash ? QStringLiteral("ready") : QStringLiteral("stale");
    if (p.kind == u"stale") p.note = qtr("picture out of date");
    return p;
}

QString JewelryStyleWindow::shownAs(const std::string& id) const { return pictureOf(id).kind; }

int JewelryStyleWindow::picturesShown() const
{
    int n = 0;
    for (const std::string& id : ticked()) n += pictureOf(id).image.isNull() ? 0 : 1;
    return n;
}

void JewelryStyleWindow::refreshBoard()
{
    const std::vector<std::string> t = ticked();
    if (t.empty()) {
        m_boardImage = QImage();
        m_picture->setPixmap(QPixmap());
        if (!m_running) m_status->setText(qtr("Tick one or more types or styles on the left to see them."));
        return;
    }
    // As many columns as make the pictures largest in the area (1 to 4), each keeping its shape (a style's 2 x 2 square,
    // a type's two side by side), its name and numbers under it.
    const double dpr = devicePixelRatioF();
    const int W = std::max(320, m_scroll->viewport()->width() - 20), H = std::max(240, m_scroll->viewport()->height() - 20);
    const int n = int(t.size()), pad = 10, band = 56;
    int bestCols = 1;
    double bestW = 0;
    for (int c = 1; c <= std::min(4, n); ++c) {
        const int rows = (n + c - 1) / c;
        const double w = std::min((W - pad * (c + 1)) / double(c), (H - pad * (rows + 1)) / double(rows) - band);
        if (w > bestW) bestW = w, bestCols = c;
    }
    const int tileW = std::max(140, int(bestW)), tileH = tileW;
    const int rows = (n + bestCols - 1) / bestCols;
    QImage img(QSize(pad + bestCols * (tileW + pad), pad + rows * (tileH + band + pad)) * dpr, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(QColor(0xf4, 0xf4, 0xf2));
    QPainter p(&img);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.setRenderHint(QPainter::Antialiasing);
    int live = 0, stale = 0, none = 0;
    for (int i = 0; i < n; ++i) {
        const Picture pic = pictureOf(t[size_t(i)]);
        const QRect r(pad + (i % bestCols) * (tileW + pad), pad + (i / bestCols) * (tileH + band + pad), tileW, tileH);
        p.fillRect(r, QColor(233, 233, 229));
        if (!pic.image.isNull()) {
            const QSize s = pic.image.size().scaled(r.size(), Qt::KeepAspectRatio);
            p.drawImage(QRect(r.center() - QPoint(s.width() / 2, s.height() / 2), s), pic.image);
        } else {
            p.setPen(QColor(140, 140, 140));
            p.drawText(r.adjusted(12, 12, -12, -12), Qt::AlignCenter | Qt::TextWordWrap, pic.note);
        }
        live += pic.kind == u"live", stale += pic.kind == u"stale", none += pic.kind == u"none";
        QFont f = font();
        f.setBold(true);
        f.setPixelSize(13);
        p.setFont(f);
        p.setPen(QColor(30, 30, 30));
        p.drawText(QRect(r.left(), r.bottom() + 4, tileW, 18), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(nameOf(t[size_t(i)]), Qt::ElideRight, tileW));
        f.setBold(false);
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(pic.kind == u"live" ? QColor(170, 30, 30) : QColor(120, 120, 120));
        QStringList sub;
        if (!pic.note.isEmpty() && pic.kind != u"none") sub << pic.note;
        if (!pic.fit.isEmpty()) sub << pic.fit;
        p.drawText(QRect(r.left(), r.bottom() + 22, tileW, 16), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(sub.join(QStringLiteral(" · ")), Qt::ElideRight, tileW));
        p.setPen(QColor(120, 120, 120));
        p.drawText(QRect(r.left(), r.bottom() + 38, tileW, 16), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(pic.weight, Qt::ElideRight, tileW));
    }
    p.end();
    m_boardImage = img;
    m_picture->setPixmap(QPixmap::fromImage(img));
    QStringList msg;
    msg << qtr("%1 side by side (nothing is added to the model until you build)", n);
    if (live) msg << qtr("%1 made on your ring", live);
    if (stale) msg << qtr("%1 pictures older than their entry", stale);
    if (none) msg << qtr("%1 without a picture", none);
    if (!m_running) m_status->setText(msg.join(QStringLiteral(" · ")));
}

void JewelryStyleWindow::previewCurrent()
{
    const std::string id = currentId();
    if (m_running || id.empty() || !m_hooks.ring) return;
    const Ring ring = m_hooks.ring();
    if (!ring.circle) {
        m_status->setText(ring.error.isEmpty() ? qtr("Select a ring circle in the model first (RingSize makes one).") : ring.error);
        return;
    }
    if (m_thread.joinable()) m_thread.join();  // the run before, finished
    if (QTreeWidgetItem* it = itemOf(id); it && it->checkState(0) != Qt::Checked && int(ticked().size()) < kMaxTicked) {
        m_filling = true;
        it->setCheckState(0, Qt::Checked);
        m_filling = false;
    }
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    m_running = true;
    m_runId = id;
    const int gen = ++m_runGeneration;
    m_progressLabel->setText(qtr("Making %1 on %2...", nameOf(id), ring.what));
    m_progressRow->show();
    m_status->setText(qtr("Making %1 on %2 (nothing is added to the model).", nameOf(id), ring.what));
    currentChanged();
    auto cancel = m_cancel;
    jw::Where where;
    where.ringCircle = true;
    where.circle = *ring.circle;
    where.scale = ring.scale;
    const QString what = ring.what;
    m_thread = std::thread([this, id, where, gen, cancel, what] {
        const auto t0 = std::chrono::steady_clock::now();
        const pv::Tile t = pv::makeTile(id, "ring", false, cancel.get(), where);
        auto sheet = std::make_shared<dn::DiagramSheet>();
        QString fit, weight, why;
        if (t.ok && !cancel->load()) {
            *sheet = jewelryTileSheet(t);  // the drawing here (hidden lines take a while); painted by the window
            if (t.fit.total()) fit = qtr("%1 of %2 criteria", t.fit.passed, t.fit.total());
            weight = qtr("%1 g", QString::number(t.weight.grams, 'f', 1));
            if (t.weight.gems) weight += qtr(", %1 stones, %2 ct", t.weight.gems, QString::number(t.weight.carats, 'f', 2));
        } else {
            why = QString::fromStdString(t.why);
        }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        QMetaObject::invokeMethod(
            this,
            [this, gen, id, sheet, fit, weight, why, seconds, what] {
                if (gen != m_runGeneration) return;
                const QImage img = why.isEmpty() ? jewelryTileImage(*sheet, 600) : QImage();
                previewFinished(gen, id, img, fit, weight + QStringLiteral(" · ") + qtr("on %1", what), why, seconds);
            },
            Qt::QueuedConnection);
    });
}

void JewelryStyleWindow::cancelPreview()
{
    if (!m_running) return;
    if (m_cancel) m_cancel->store(true);
    ++m_runGeneration;
    m_running = false;
    m_progressRow->hide();
    m_status->setText(qtr("Cancelled: nothing was added to the model."));
    currentChanged();
}

QString JewelryStyleWindow::readyText(const std::string& id, const std::string& piece) const
{
    const auto it = m_ready.find(id + "|" + piece);
    return it == m_ready.end() ? QString() : it->second;
}

void JewelryStyleWindow::startReadyCheck(const std::string& id, const std::string& piece)
{
    const std::string key = id + "|" + piece;
    if (m_ready.count(key)) return;
    if (m_checkRunning) {
        m_checkWanted = key;  // after the one being worked out
        return;
    }
    if (m_checkThread.joinable()) m_checkThread.join();  // the one before, finished
    m_checkRunning = true;
    m_checkWanted.clear();
    m_checkCancel = std::make_shared<std::atomic<bool>>(false);
    auto cancel = m_checkCancel;
    m_checkThread = std::thread([this, id, piece, key, cancel] {
        jw::Piece p;
        std::string why;
        QString html;
        if (jw::buildId(id, piece, p, why, {}, cancel.get()) && !cancel->load()) {
            namespace jr = dn::jewelry::ready;
            jr::Report r;
            jr::Options o;
            if (jr::check(p, o, r, why)) {
                const QString head = r.ready() ? qtr("ready") : qtr("%1 problem(s)", r.fails);
                html = QStringLiteral("<b>%1</b> <span style='color:%3'>%2</span>")
                           .arg(qtr("Production checks (%1)", QString::fromStdString(r.standard.name)).toHtmlEscaped(), head.toHtmlEscaped(),
                                r.ready() ? QStringLiteral("#2f6f3e") : QStringLiteral("#9a3412"));
                if (r.warns) html += QStringLiteral(" <span style='color:#a16207'>%1</span>").arg(qtr("%1 warning(s)", r.warns).toHtmlEscaped());
                html += QStringLiteral("<br>");
                int n = 0;
                for (const auto& it : r.items) {
                    if (it.level != "fail" && it.level != "warn") continue;
                    if (n++ == 5) break;
                    html += QStringLiteral("<span style='color:%1'>%2 %3</span><br>")
                                .arg(it.level == "fail" ? QStringLiteral("#9a3412") : QStringLiteral("#a16207"),
                                     QString::fromStdString(it.check).toHtmlEscaped(), QString::fromStdString(it.text).toHtmlEscaped());
                }
                // What passed, briefly: the thinnest wall and prong, and the sprues.
                for (const auto& it : r.items)
                    if (it.level == "pass" && (it.check == "wall" || it.check == "prong" || it.check == "grip" || it.check == "comfort"))
                        html += QStringLiteral("<span style='color:#2f6f3e'>%1 %2</span><br>")
                                    .arg(QString::fromStdString(it.check).toHtmlEscaped(), QString::fromStdString(it.text).toHtmlEscaped());
                for (const auto& it : r.items)
                    if (it.check == "sprues") html += QStringLiteral("<span style='color:#888'>%1</span><br>").arg(QString::fromStdString(it.text).toHtmlEscaped());
                html += QStringLiteral("<span style='color:#888'>%1</span><br>")
                            .arg(qtr("check jewelry_ready (card 66E); Tools > Scale Tools > Make Ready gets it ready to cast or print").toHtmlEscaped());
            }
        }
        if (html.isEmpty())
            html = QStringLiteral("<b>%1</b><br><span style='color:#888'>%2</span>")
                       .arg(qtr("Production checks").toHtmlEscaped(), qtr("Not checked: %1", QString::fromStdString(why.empty() ? std::string("cancelled") : why)).toHtmlEscaped());
        QMetaObject::invokeMethod(
            this,
            [this, key, html, cancel] {
                m_checkRunning = false;
                if (!cancel->load()) m_ready[key] = html;
                if (m_checkThread.joinable()) m_checkThread.join();
                const std::string next = m_checkWanted;
                m_checkWanted.clear();
                currentChanged();  // shows it when it is the one picked, or starts the one picked now
                if (!next.empty() && !m_ready.count(next) && !m_checkRunning) {
                    const size_t bar = next.find('|');
                    startReadyCheck(next.substr(0, bar), next.substr(bar + 1));
                }
            },
            Qt::QueuedConnection);
    });
}

void JewelryStyleWindow::previewFinished(int generation, const std::string& id, QImage image, QString fit, QString weight, QString why, double seconds)
{
    if (generation != m_runGeneration) return;
    m_running = false;
    m_progressRow->hide();
    currentChanged();
    if (!why.isEmpty() || image.isNull()) {
        m_status->setText(qtr("%1 was not made: %2", nameOf(id), why.isEmpty() ? qtr("nothing made") : why));
        return;
    }
    Picture p;
    p.image = image;
    p.kind = QStringLiteral("live");
    p.fit = fit;
    p.weight = weight;
    p.note = qtr("on your ring");
    m_live[id] = p;
    refreshBoard();
    m_status->setText(qtr("%1 made on your ring in %2 s (nothing was added to the model).", nameOf(id), QString::number(seconds, 'f', 1)));
}

QString JewelryStyleWindow::status() const { return m_status->text(); }
QString JewelryStyleWindow::infoText() const { return m_info->text() + m_checks->text(); }

void JewelryStyleWindow::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    refreshBoard();
    QTimer::singleShot(0, this, [this] { refreshBoard(); });
}

void JewelryStyleWindow::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    QTimer::singleShot(0, this, [this] { refreshBoard(); });
}
