// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// See ArchStyleWindow.h.
#include "FloatAboveMain.h"
#include "ArchStyleWindow.h"

#include <QComboBox>
#include <QCompleter>
#include <QGridLayout>
#include <QInputDialog>
#include <QSignalBlocker>
#include <QSlider>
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
#include <QMap>
#include <QPainter>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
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
#include <set>

#include "DiagramPaint.h"
#include "Language.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/ArchStrength.h"  // card 65F
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStyleOwn.h"  // card 65F
#include "core/arch/ArchTypology.h"

namespace st = dn::arch::style;
namespace pv = dn::arch::previews;

namespace {

constexpr int kMaxTicked = 8;
constexpr int kIdRole = Qt::UserRole;
constexpr int kSearchRole = Qt::UserRole + 1;
constexpr int kInfoRole = Qt::UserRole + 2;

bool zh() { return dn::currentLanguage() == u"zh_CN"; }

struct Entry {
    QString id, parent, name, nameZh, period, region, summary, summaryZh, search;
    bool architect = false, own = false;
};

std::vector<Entry> entries()
{
    std::vector<Entry> out;
    for (const std::string& sid : st::allIds()) {
        if (sid == "neutral") continue;  // the base every style lays itself over, not a style to choose
        const bool own = st::originOf(sid) != st::Origin::Library;
        const std::string text = own ? st::ownStyleText(sid) : st::libraryText(sid);
        const QJsonObject o = QJsonDocument::fromJson(QByteArray::fromStdString(text)).object();
        const QJsonObject a = o.value(QStringLiteral("about")).toObject();
        Entry e;
        e.id = QString::fromStdString(sid);
        e.parent = o.value(QStringLiteral("parent")).toString();
        e.name = a.value(QStringLiteral("name")).toString(e.id);
        e.nameZh = a.value(QStringLiteral("name_zh")).toString();
        e.period = a.value(QStringLiteral("period")).toString();
        e.region = a.value(QStringLiteral("region")).toString();
        e.summary = a.value(QStringLiteral("summary")).toString();
        e.summaryZh = a.value(QStringLiteral("summary_zh")).toString();
        e.own = own;
        // The library's architect styles say so in their note (card 49E); their about lists the architect.
        e.architect = !own && o.value(QStringLiteral("_note")).toString().contains(QStringLiteral("49E architect"), Qt::CaseInsensitive);
        QStringList words{e.id, e.name, e.nameZh, e.period, e.region};
        for (const char* key : {"aliases", "keywords", "architects"})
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

QString info(const Entry& e)
{
    QStringList where;
    if (!e.period.isEmpty()) where << e.period;
    if (!e.region.isEmpty()) where << e.region;
    const QString summary = zh() && !e.summaryZh.isEmpty() ? e.summaryZh : e.summary;
    return QStringLiteral("<b>%1</b><br><span style='color:#888'>%2</span><br>%3")
        .arg(label(e).toHtmlEscaped(), where.join(QStringLiteral(" · ")).toHtmlEscaped(), summary.toHtmlEscaped());
}

QTreeWidgetItem* group(QTreeWidget* tree, const QString& title)
{
    auto* g = new QTreeWidgetItem(tree, {title});
    QFont f = g->font(0);
    f.setBold(true);
    g->setFont(0, f);
    g->setFlags(Qt::ItemIsEnabled);
    return g;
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
    const QString base = QStringLiteral(":/arch_styles/previews/") + QString::fromStdString(id);
    QFile f(base + QStringLiteral(".json"));
    std::string why;
    if (f.open(QIODevice::ReadOnly) && pv::readMeta(f.readAll().toStdString(), r.meta, why)) {
        r.image = QImage(base + QStringLiteral(".png"));
        r.ok = !r.image.isNull();
    }
    return cache[id] = std::move(r);
}

}  // namespace

ArchStyleWindow::ArchStyleWindow(QWidget* parent, Hooks hooks) : QWidget(parent, kFloatAboveMain), m_hooks(std::move(hooks))
{
    floatAboveMain(this);  // stays above the main window (FloatAboveMain.h)
    setObjectName(QStringLiteral("ArchStyleWindow"));
    setWindowTitle(qtr("Architectural style"));
    resize(1240, 800);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);

    auto* how = new QLabel(qtr("1  Tick styles on the left, up to 8: their ready-made pictures show at once    2  Pick one and press Preview "
                               "on my masses to see it on the selected masses    3  Build in the model"),
                           this);
    how->setObjectName(QStringLiteral("archStyleHow"));
    how->setWordWrap(true);
    how->setStyleSheet(QStringLiteral("color: palette(mid); padding: 2px 0 4px 0;"));
    root->addWidget(how);

    auto* split = new QSplitter(Qt::Horizontal, this);
    root->addWidget(split, 1);

    // Left: the styles.
    auto* left = new QWidget(split);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 6, 0);
    lv->setSpacing(6);
    m_search = new QLineEdit(left);
    m_search->setObjectName(QStringLiteral("archStyleSearch"));
    m_search->setPlaceholderText(qtr("Search styles, architects, periods, places (English or Chinese)"));
    m_search->setClearButtonEnabled(true);
    lv->addWidget(m_search);
    m_tree = new QTreeWidget(left);
    m_tree->setObjectName(QStringLiteral("archStyleTree"));
    m_tree->setHeaderHidden(true);
    m_tree->setColumnCount(1);
    m_tree->setUniformRowHeights(true);
    lv->addWidget(m_tree, 1);
    auto* tickRow = new QHBoxLayout;
    m_tickedLabel = new QLabel(left);
    m_tickedLabel->setObjectName(QStringLiteral("archStyleTicked"));
    auto* clear = new QPushButton(qtr("Untick all"), left);
    tickRow->addWidget(m_tickedLabel, 1);
    tickRow->addWidget(clear);
    lv->addLayout(tickRow);
    m_info = new QLabel(left);
    m_info->setObjectName(QStringLiteral("archStyleInfo"));
    m_info->setWordWrap(true);
    m_info->setTextFormat(Qt::RichText);
    m_info->setMinimumHeight(96);
    m_info->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_info->setStyleSheet(QStringLiteral("QLabel { background: palette(base); border-radius: 6px; padding: 8px; }"));
    lv->addWidget(m_info);
    // Card 65F: the picked style tuned: a second style mixed in, a work, a strength; kept as my style.
    {
        auto* grid = new QGridLayout;
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(6);
        grid->setVerticalSpacing(4);
        m_mixWith = new QComboBox(left);
        m_mixWith->setObjectName(QStringLiteral("archStyleMixWith"));
        m_mixWith->setEditable(true);
        m_mixWith->setInsertPolicy(QComboBox::NoInsert);
        m_mixWith->setMaxVisibleItems(20);
        m_mixWith->addItem(qtr("(no mix)"), QString());
        {
            std::vector<Entry> all = entries();
            std::sort(all.begin(), all.end(), [](const Entry& a, const Entry& b) { return a.name.toLower() < b.name.toLower(); });
            for (const Entry& e : all) m_mixWith->addItem(label(e), e.id);
        }
        m_mixWith->completer()->setFilterMode(Qt::MatchContains);
        m_mixWith->completer()->setCaseSensitivity(Qt::CaseInsensitive);
        m_mixWith->completer()->setCompletionMode(QCompleter::PopupCompletion);
        m_mixWith->setToolTip(qtr("A second style mixed into the picked one: numbers averaged by the weight, words from the heavier"));
        m_mixWeight = new QSlider(Qt::Horizontal, left);
        m_mixWeight->setObjectName(QStringLiteral("archStyleMixWeight"));
        m_mixWeight->setRange(0, 100);
        m_mixWeight->setValue(30);
        m_mixWeight->setToolTip(qtr("How much of the second style (the picked one keeps the rest)"));
        m_mixLabel = new QLabel(left);
        m_mixLabel->setMinimumWidth(40);
        m_work = new QComboBox(left);
        m_work->setObjectName(QStringLiteral("archStyleWork"));
        // Long names must not widen the left side (the board keeps its room).
        for (QComboBox* c : {m_mixWith, m_work}) {
            c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            c->setMinimumContentsLength(14);
        }
        m_work->setToolTip(qtr("A representative work of the picked style: its own parameters and moves laid over the style (a reference, never a copy)"));
        m_strength = new QSlider(Qt::Horizontal, left);
        m_strength->setObjectName(QStringLiteral("archStyleStrength"));
        m_strength->setRange(0, 100);
        m_strength->setValue(100);
        m_strength->setToolTip(qtr("How strongly the style is used: lower, its numbers go toward plain ones and fewer of its features apply"));
        m_strengthLabel = new QLabel(left);
        m_strengthLabel->setMinimumWidth(40);
        grid->addWidget(new QLabel(qtr("Mix with"), left), 0, 0);
        grid->addWidget(m_mixWith, 0, 1, 1, 2);
        grid->addWidget(m_mixWeight, 1, 1);
        grid->addWidget(m_mixLabel, 1, 2);
        grid->addWidget(new QLabel(qtr("Work"), left), 2, 0);
        grid->addWidget(m_work, 2, 1, 1, 2);
        grid->addWidget(new QLabel(qtr("Strength"), left), 3, 0);
        grid->addWidget(m_strength, 3, 1);
        grid->addWidget(m_strengthLabel, 3, 2);
        grid->setColumnStretch(1, 1);
        lv->addLayout(grid);
        m_tuneNote = new QLabel(left);
        m_tuneNote->setObjectName(QStringLiteral("archStyleTuneNote"));
        m_tuneNote->setWordWrap(true);
        m_tuneNote->setStyleSheet(QStringLiteral("color: palette(mid);"));
        lv->addWidget(m_tuneNote);
        m_save = new QPushButton(qtr("Save as my style..."), left);
        m_save->setObjectName(QStringLiteral("archStyleSave"));
        m_save->setToolTip(qtr("Keep the picked style as tuned here (mix, work, strength) among your own styles"));
        lv->addWidget(m_save);
    }
    // Card 65C: what becomes of the masses: kept as they are, or laid out by the style's type.
    auto* typeRow = new QHBoxLayout;
    auto* typeLabel = new QLabel(qtr("Mass:"), left);
    m_typology = new QComboBox(left);
    m_typology->setObjectName(QStringLiteral("archStyleTypology"));
    m_typology->addItems({qtr("Keep as they are"), qtr("Regroup by style")});
    m_typology->setToolTip(qtr("Keep: build on the masses as they are (a warning when they do not suit the style's type). Regroup by style: lay "
                               "their footprints out by the type first (a one-storey courtyard, a round ring ...); the original masses are kept on "
                               "their own layer."));
    m_typology->setCurrentIndex(QSettings().value(QStringLiteral("archStyles/regroup"), false).toBool() ? 1 : 0);
    typeRow->addWidget(typeLabel);
    typeRow->addWidget(m_typology, 1);
    lv->addLayout(typeRow);
    m_typeWarn = new QLabel(left);
    m_typeWarn->setObjectName(QStringLiteral("archStyleTypeWarning"));
    m_typeWarn->setWordWrap(true);
    m_typeWarn->setStyleSheet(QStringLiteral("QLabel { color: #9a3412; background: #fff4e5; border-radius: 6px; padding: 6px; }"));
    m_typeWarn->hide();
    lv->addWidget(m_typeWarn);
    m_previewButton = new QPushButton(left);
    m_previewButton->setObjectName(QStringLiteral("archStylePreview"));
    lv->addWidget(m_previewButton);
    m_build = new QPushButton(left);
    m_build->setObjectName(QStringLiteral("archStyleBuild"));
    m_build->setDefault(true);
    lv->addWidget(m_build);

    // Right: the comparison.
    auto* right = new QWidget(split);
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(6, 0, 0, 0);
    rv->setSpacing(6);
    auto* bar = new QHBoxLayout;
    m_view = new QComboBox(right);
    m_view->setObjectName(QStringLiteral("archStyleView"));
    m_view->addItems({qtr("Axonometric"), qtr("Plan")});
    m_detail = new QComboBox(right);
    m_detail->setObjectName(QStringLiteral("archStyleDetail"));
    m_detail->addItems({qtr("Simple"), qtr("Full detail"), qtr("Masses only")});
    m_detail->setToolTip(qtr("How Preview on my masses builds (the ready-made pictures are simple detail)"));
    m_view->setToolTip(qtr("How Preview on my masses draws (the ready-made pictures are axonometric)"));
    bar->addWidget(new QLabel(qtr("Preview"), right));
    bar->addWidget(m_view);
    bar->addWidget(m_detail);
    bar->addStretch(1);
    rv->addLayout(bar);
    m_masses = new QLabel(right);
    m_masses->setObjectName(QStringLiteral("archStyleMasses"));
    m_masses->setWordWrap(true);
    m_masses->setStyleSheet(QStringLiteral("color: palette(mid);"));
    m_masses->setText(qtr("Ready-made pictures: each style on the same slab, 30 x 18 x 12 m, simple detail. Nothing is built to browse."));
    rv->addWidget(m_masses);
    m_progressRow = new QWidget(right);
    m_progressRow->setObjectName(QStringLiteral("archStyleProgress"));
    auto* pr = new QHBoxLayout(m_progressRow);
    pr->setContentsMargins(0, 0, 0, 0);
    m_progress = new QProgressBar(m_progressRow);
    m_progress->setRange(0, 0);
    m_progress->setMaximumWidth(220);
    m_progressLabel = new QLabel(m_progressRow);
    auto* cancel = new QPushButton(qtr("Cancel"), m_progressRow);
    cancel->setObjectName(QStringLiteral("archStyleCancel"));
    pr->addWidget(m_progress);
    pr->addWidget(m_progressLabel, 1);
    pr->addWidget(cancel);
    m_progressRow->hide();
    rv->addWidget(m_progressRow);
    m_scroll = new QScrollArea(right);
    m_scroll->setAlignment(Qt::AlignCenter);
    m_scroll->setStyleSheet(QStringLiteral("QScrollArea { background: #f4f4f2; border: none; }"));
    m_picture = new QLabel(m_scroll);
    m_picture->setObjectName(QStringLiteral("archStyleBoard"));
    m_picture->setAlignment(Qt::AlignCenter);
    m_scroll->setWidget(m_picture);
    m_scroll->setWidgetResizable(true);
    rv->addWidget(m_scroll, 1);
    auto* foot = new QHBoxLayout;
    m_status = new QLabel(right);
    m_status->setObjectName(QStringLiteral("archStyleStatus"));
    m_status->setWordWrap(true);
    foot->addWidget(m_status, 1);
    auto* png = new QPushButton(qtr("Export PNG..."), right);
    png->setObjectName(QStringLiteral("archStyleExport_png"));
    connect(png, &QPushButton::clicked, this, [this] { exportPng(); });
    foot->addWidget(png);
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
    connect(m_typology, &QComboBox::currentIndexChanged, this, [this](int i) {
        QSettings().setValue(QStringLiteral("archStyles/regroup"), i == 1);
        updateTypeWarning();
    });
    // Card 65F: tuning builds nothing; the note says what Preview and Build will use.
    connect(m_mixWith, qOverload<int>(&QComboBox::activated), this, [this](int) { tuningChanged(); });
    connect(m_mixWeight, &QSlider::valueChanged, this, [this](int) { tuningChanged(); });
    connect(m_work, qOverload<int>(&QComboBox::activated), this, [this](int) { tuningChanged(); });
    connect(m_strength, &QSlider::valueChanged, this, [this](int) { tuningChanged(); });
    connect(m_save, &QPushButton::clicked, this, [this] {
        const std::string id = currentId();
        if (id.empty()) return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, qtr("Save as my style"), qtr("Name of your style:"), QLineEdit::Normal,
                                                   qtr("My %1", nameOf(id).section(QStringLiteral("  "), 0, 0)), &ok);
        if (ok && !name.trimmed().isEmpty()) saveAsMine(name.trimmed());
    });
    currentChanged();
}

// ---- card 65F: tuning the picked style

std::string ArchStyleWindow::currentId() const
{
    QTreeWidgetItem* it = m_tree ? m_tree->currentItem() : nullptr;
    return it ? it->data(0, kIdRole).toString().toStdString() : std::string();
}

void ArchStyleWindow::fillWorks()
{
    if (!m_work || m_worksFor == currentId()) return;  // the same style: its list and the work picked stay
    m_worksFor = currentId();
    const QSignalBlocker block(m_work);
    m_work->clear();
    m_work->addItem(qtr("(no work)"), QString());
    for (const std::string& w : st::worksOf(currentId())) m_work->addItem(QString::fromStdString(w), QString::fromStdString(w));
    m_work->setEnabled(m_work->count() > 1);
}

std::vector<std::string> ArchStyleWindow::works() const
{
    std::vector<std::string> out;
    for (int i = 1; m_work && i < m_work->count(); ++i) out.push_back(m_work->itemData(i).toString().toStdString());
    return out;
}

namespace {
st::Composed composedOf(const std::string& id, const QComboBox* mixWith, const QSlider* weight, const QComboBox* work, const QSlider* strength)
{
    st::Composed c;
    c.style = id;
    // An item picked, else the text as typed (an id or a name).
    const QString t = mixWith->currentText().trimmed();
    const int at = mixWith->findText(t, Qt::MatchExactly);
    c.with = (at >= 0 ? mixWith->itemData(at).toString() : t).toStdString();
    if (c.with == id) c.with.clear();
    c.weight = c.with.empty() ? 0 : weight->value() / 100.0;
    c.work = work->currentData().toString().toStdString();
    c.strength = strength->value() / 100.0;
    return c;
}
}  // namespace

bool ArchStyleWindow::tuned() const
{
    const st::Composed c = composedOf(currentId(), m_mixWith, m_mixWeight, m_work, m_strength);
    return (!c.with.empty() && c.weight > 0) || !c.work.empty() || c.strength < 0.999;
}

std::string ArchStyleWindow::composedOptions() const
{
    return st::composedOptions(composedOf(currentId(), m_mixWith, m_mixWeight, m_work, m_strength));
}

bool ArchStyleWindow::setMix(const std::string& with, int weightPercent)
{
    int at = with.empty() ? 0 : m_mixWith->findData(QString::fromStdString(with));
    if (at < 0) at = m_mixWith->findText(QString::fromStdString(with), Qt::MatchContains);
    if (at < 0) return false;
    m_mixWith->setCurrentIndex(at);
    m_mixWeight->setValue(std::clamp(weightPercent, 0, 100));
    tuningChanged();
    return true;
}

bool ArchStyleWindow::setWork(const std::string& work)
{
    const int at = work.empty() ? 0 : m_work->findData(QString::fromStdString(work));
    if (at < 0) return false;
    m_work->setCurrentIndex(at);
    tuningChanged();
    return true;
}

void ArchStyleWindow::setStrength(int percent) { m_strength->setValue(std::clamp(percent, 0, 100)); }

QStringList ArchStyleWindow::tuneParts() const
{
    const std::string id = currentId();
    if (id.empty()) return {};
    const st::Composed c = composedOf(id, m_mixWith, m_mixWeight, m_work, m_strength);
    QStringList parts;
    if (!c.with.empty() && c.weight > 0) parts << qtr("mixed with %1 at %2 %", nameOf(c.with).section(QStringLiteral("  "), 0, 0), int(std::lround(c.weight * 100)));
    if (!c.work.empty()) parts << qtr("work: %1", QString::fromStdString(c.work));
    if (c.strength < 0.999) parts << qtr("strength %1 %", int(std::lround(c.strength * 100)));
    return parts;
}

QString ArchStyleWindow::tuneNote() const
{
    if (currentId().empty()) return {};
    const QStringList parts = tuneParts();
    if (parts.isEmpty()) return qtr("As written. Mix, a work or a lower strength tune it; Preview builds the tuned style on your masses.");
    return qtr("Tuned: %1. The board shows the style as written; Preview builds the tuned one.", parts.join(QStringLiteral(", ")));
}

void ArchStyleWindow::tuningChanged()
{
    if (!m_mixLabel) return;
    m_mixLabel->setText(QStringLiteral("%1 %").arg(m_mixWeight->value()));
    m_strengthLabel->setText(QStringLiteral("%1 %").arg(m_strength->value()));
    // A picture made on the masses with other tuning no longer stands for this one.
    if (const std::string id = currentId(); !id.empty() && m_live.count(id) && m_live[id].tune != QString::fromStdString(composedOptions())) {
        m_live.erase(id);
        refreshBoard();
    }
    m_tuneNote->setText(tuneNote());
}

std::string ArchStyleWindow::saveAsMine(const QString& name)
{
    const std::string id = currentId();
    if (id.empty()) return {};
    st::Json composed, own;
    std::string why, path;
    const st::Composed c = composedOf(id, m_mixWith, m_mixWeight, m_work, m_strength);
    const std::string folder = st::userFolder();
    if (!st::compose(c, composed, why) || !st::asOwnStyle(composed, name.toStdString(), own, why) ||
        (folder.empty() && (why = "no folder for your styles is set", true)) || !st::saveUserStyle(folder, own, path, why)) {
        m_status->setText(qtr("Not saved: %1", QString::fromStdString(why)));
        return {};
    }
    const std::string newId = own.str("id");
    fillTree();
    applyFilter();
    pick(newId);
    m_status->setText(qtr("Saved as %1 (%2) in your styles: %3", name, QString::fromStdString(newId), QString::fromStdString(path)));
    return newId;
}

bool ArchStyleWindow::regroup() const { return m_typology && m_typology->currentIndex() == 1; }

void ArchStyleWindow::setRegroup(bool on)
{
    if (m_typology) m_typology->setCurrentIndex(on ? 1 : 0);
}

QString ArchStyleWindow::typeWarning() const { return m_typeWarn && !m_typeWarn->isHidden() ? m_typeWarn->text() : QString(); }

// Card 65C: Keep, and the masses do not suit the picked style's type: say how far off they are (from the masses' boxes:
// cheap, no building made).
void ArchStyleWindow::updateTypeWarning()
{
    if (!m_typeWarn) return;
    QTreeWidgetItem* it = m_tree ? m_tree->currentItem() : nullptr;
    const std::string id = it ? it->data(0, kIdRole).toString().toStdString() : std::string();
    QString text;
    if (!id.empty() && !regroup() && m_hooks.masses) {
        st::Json style;
        std::string why;
        if (st::resolve(id, style, why) && dn::arch::typology::read(style).has) {
            const Masses ms = m_hooks.masses();
            const auto j = dn::arch::typology::judge(style, ms.list, ms.unitsPerMetre, 0.001 * ms.unitsPerMetre);
            QStringList lines;
            for (const std::string& l : zh() ? j.zh : j.en) lines << QString::fromStdString(l);
            if (j.poor) text = qtr("On %1: ", ms.what) + lines.join(u' ');
        }
    }
    m_typeWarn->setText(text);
    m_typeWarn->setVisible(!text.isEmpty());
}

ArchStyleWindow::~ArchStyleWindow()
{
    // A preview under way: its answer is dropped; the window waits for its thread to stop.
    if (m_cancel) m_cancel->store(true);
    if (m_thread.joinable()) m_thread.join();
}

void ArchStyleWindow::fillTree()
{
    m_filling = true;
    m_tree->clear();
    const std::vector<Entry> all = entries();
    m_count = int(all.size());
    QMap<QString, const Entry*> byId;
    for (const Entry& e : all) byId.insert(e.id, &e);
    int nStyles = 0, nArchitects = 0, nOwn = 0;
    for (const Entry& e : all) (e.own ? nOwn : e.architect ? nArchitects : nStyles)++;
    QTreeWidgetItem* gStyles = group(m_tree, qtr("Styles and movements (%1)", nStyles));
    QTreeWidgetItem* gArch = group(m_tree, qtr("Architects (%1)", nArchitects));
    QTreeWidgetItem* gOwn = nOwn ? group(m_tree, qtr("My styles (%1)", nOwn)) : nullptr;
    QMap<QString, QTreeWidgetItem*> made;     // style id -> its row
    QMap<QString, QTreeWidgetItem*> headers;  // an architect group's movement -> its heading
    auto rowFor = [&](const Entry& e, QTreeWidgetItem* under) {
        auto* it = new QTreeWidgetItem(under, {label(e)});
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        it->setCheckState(0, Qt::Unchecked);
        it->setData(0, kIdRole, e.id);
        it->setData(0, kSearchRole, e.search);
        it->setData(0, kInfoRole, info(e));
        it->setToolTip(0, (zh() && !e.summaryZh.isEmpty()) ? e.summaryZh : e.summary);
        made.insert(e.id, it);
        return it;
    };
    // Parents before children: a style's row goes under its parent's when that is one of the same group.
    std::function<QTreeWidgetItem*(const Entry&)> place = [&](const Entry& e) -> QTreeWidgetItem* {
        if (auto it = made.find(e.id); it != made.end()) return *it;
        if (e.own) return rowFor(e, gOwn);
        const Entry* p = byId.value(e.parent, nullptr);
        if (e.architect) {
            if (p && p->architect) return rowFor(e, place(*p));  // an architect's period under the architect
            const QString movement = p ? label(*p) : qtr("Other");
            QTreeWidgetItem*& h = headers[movement];
            if (!h) {
                h = new QTreeWidgetItem(gArch, {movement});
                h->setFlags(Qt::ItemIsEnabled);
                h->setForeground(0, QColor(130, 130, 130));
            }
            return rowFor(e, h);
        }
        if (p && !p->architect && !p->own) return rowFor(e, place(*p));
        return rowFor(e, gStyles);
    };
    for (const Entry& e : all) place(e);
    gStyles->sortChildren(0, Qt::AscendingOrder);
    gArch->sortChildren(0, Qt::AscendingOrder);
    for (QTreeWidgetItem* g : {gStyles, gArch, gOwn})
        if (g) g->setExpanded(true);
    m_filling = false;
}

QTreeWidgetItem* ArchStyleWindow::itemOf(const std::string& id) const
{
    const QString want = QString::fromStdString(id);
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if ((*it)->data(0, kIdRole).toString() == want) return *it;
    // A name in either language, any case.
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
        const QString id2 = (*it)->data(0, kIdRole).toString();
        if (id2.isEmpty()) continue;
        if ((*it)->text(0).split(QStringLiteral("  ")).contains(want, Qt::CaseInsensitive)) return *it;
    }
    return nullptr;
}

QString ArchStyleWindow::nameOf(const std::string& id) const
{
    const QTreeWidgetItem* it = itemOf(id);
    return it ? it->text(0) : QString::fromStdString(id);
}

std::vector<std::string> ArchStyleWindow::ticked() const
{
    std::vector<std::string> out;
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if (!(*it)->data(0, kIdRole).toString().isEmpty() && (*it)->checkState(0) == Qt::Checked)
            out.push_back((*it)->data(0, kIdRole).toString().toStdString());
    return out;
}

void ArchStyleWindow::applyFilter()
{
    const QStringList words = m_search->text().toLower().split(u' ', Qt::SkipEmptyParts);
    // A row shows when it matches every word, or a row under it does; groups and headings when anything under them shows.
    std::function<bool(QTreeWidgetItem*)> visit = [&](QTreeWidgetItem* it) {
        bool any = false;
        for (int i = 0; i < it->childCount(); ++i) any = visit(it->child(i)) || any;
        const QString hay = it->data(0, kSearchRole).toString();
        bool self = !hay.isEmpty();
        for (const QString& w : words) self = self && hay.contains(w);
        if (words.isEmpty()) self = !hay.isEmpty();
        const bool show = self || any || (words.isEmpty() && it->childCount() > 0);
        it->setHidden(!show);
        if (!words.isEmpty() && any) it->setExpanded(true);
        return show;
    };
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) visit(m_tree->topLevelItem(i));
}

void ArchStyleWindow::setFilter(const QString& text) { m_search->setText(text); }

void ArchStyleWindow::ticksChanged(QTreeWidgetItem* item)
{
    if (m_filling) return;
    std::vector<std::string> t = ticked();
    if (item && item->checkState(0) == Qt::Checked && int(t.size()) > kMaxTicked) {
        m_filling = true;
        item->setCheckState(0, Qt::Unchecked);
        m_filling = false;
        m_status->setText(qtr("At most %1 styles side by side: untick one first.", kMaxTicked));
        return;
    }
    if (item && item->checkState(0) == Qt::Checked) m_tree->setCurrentItem(item);
    QStringList ids;
    for (const auto& s : t) ids << QString::fromStdString(s);
    QSettings().setValue(QStringLiteral("archStyles/ticked"), ids);
    m_tickedLabel->setText(qtr("%1 of %2 ticked", int(t.size()), kMaxTicked));
    refreshBoard();
}

void ArchStyleWindow::currentChanged()
{
    QTreeWidgetItem* it = m_tree->currentItem();
    const bool style = it && !it->data(0, kIdRole).toString().isEmpty();
    m_info->setText(style ? it->data(0, kInfoRole).toString() : qtr("Click a style to read about it."));
    const QString name = style ? it->text(0).section(QStringLiteral("  "), 0, 0) : QString();
    m_build->setEnabled(style && !m_running);
    m_build->setText(style ? qtr("Build \"%1\" in the model", name) : qtr("Build in the model"));
    m_previewButton->setEnabled(style && !m_running);
    m_previewButton->setText(style ? qtr("Preview \"%1\" on my masses", name) : qtr("Preview on my masses"));
    updateTypeWarning();  // card 65C
    // Card 65F: the picked style's works; the work picked before was the other style's.
    fillWorks();
    if (m_save) m_save->setEnabled(style);
    if (m_mixLabel) tuningChanged();
}

bool ArchStyleWindow::pick(const std::string& id)
{
    QTreeWidgetItem* it = itemOf(id);
    if (!it) return false;
    m_tree->setCurrentItem(it);
    m_tree->scrollToItem(it);
    return true;
}

void ArchStyleWindow::buildCurrent()
{
    QTreeWidgetItem* it = m_tree->currentItem();
    if (!it || it->data(0, kIdRole).toString().isEmpty() || m_running) return;
    const std::string id = it->data(0, kIdRole).toString().toStdString();
    if (tuned() && m_hooks.buildOptions) m_status->setText(m_hooks.buildOptions(composedOptions(), regroup()));  // card 65F
    else if (m_hooks.buildWith) m_status->setText(m_hooks.buildWith(id, regroup()));  // card 65C
    else if (m_hooks.build) m_status->setText(m_hooks.build(id));
}

void ArchStyleWindow::showStyles(const std::vector<std::string>& styles)
{
    std::vector<std::string> want = styles;
    if (want.empty())
        for (const QString& s : QSettings().value(QStringLiteral("archStyles/ticked")).toStringList()) want.push_back(s.toStdString());
    if (want.empty()) want = {"classical", "modernist", "chinese-courtyard", "huizhou"};
    m_filling = true;
    for (const std::string& id : ticked())
        if (QTreeWidgetItem* it = itemOf(id)) it->setCheckState(0, Qt::Unchecked);
    QTreeWidgetItem* first = nullptr;
    int n = 0;
    for (const std::string& id : want) {
        QTreeWidgetItem* it = itemOf(id);
        if (!it || n >= kMaxTicked) continue;
        it->setCheckState(0, Qt::Checked);
        for (QTreeWidgetItem* p = it->parent(); p; p = p->parent()) p->setExpanded(true);
        if (!first) first = it;
        ++n;
    }
    m_filling = false;
    if (first && !m_tree->currentItem()) m_tree->setCurrentItem(first);
    m_tickedLabel->setText(qtr("%1 of %2 ticked", n, kMaxTicked));
    QStringList ids;
    for (const auto& id : ticked()) ids << QString::fromStdString(id);
    QSettings().setValue(QStringLiteral("archStyles/ticked"), ids);
    refreshBoard();
}

ArchStyleWindow::Picture ArchStyleWindow::pictureOf(const std::string& id) const
{
    if (auto it = m_live.find(id); it != m_live.end()) return it->second;
    Picture p;
    const Ready& r = readyOf(id);
    if (!r.ok) {
        p.kind = QStringLiteral("none");
        p.note = qtr("No ready-made picture: pick it and press Preview on my masses");
        return p;
    }
    p.image = r.image;
    p.fit = r.meta.total ? qtr("%1 of %2 traits", r.meta.passed, r.meta.total) : QString();
    // Older than the style (its JSON changed since the picture was made): still shown, marked.
    p.kind = pv::styleHash(id) == r.meta.hash ? QStringLiteral("ready") : QStringLiteral("stale");
    p.note = p.kind == u"stale" ? qtr("picture out of date") : QString();
    return p;
}

QString ArchStyleWindow::shownAs(const std::string& id) const { return pictureOf(id).kind; }

int ArchStyleWindow::picturesShown() const
{
    int n = 0;
    for (const std::string& id : ticked()) n += pictureOf(id).image.isNull() ? 0 : 1;
    return n;
}

void ArchStyleWindow::refreshBoard()
{
    const std::vector<std::string> t = ticked();
    if (t.empty()) {
        m_boardImage = QImage();
        m_picture->setPixmap(QPixmap());
        m_status->setText(qtr("Tick one or more styles on the left to see them."));
        return;
    }
    // As many columns as make the pictures largest in the area (1 to 4), each picture keeping its shape, its name under it.
    const double dpr = devicePixelRatioF();
    const int W = std::max(320, m_scroll->viewport()->width() - 20), H = std::max(240, m_scroll->viewport()->height() - 20);
    const double aspect = 300.0 / 310.0;
    const int n = int(t.size()), pad = 10, band = 40;
    int bestCols = 1;
    double bestW = 0;
    for (int c = 1; c <= std::min(4, n); ++c) {
        const int rows = (n + c - 1) / c;
        const double w = std::min((W - pad * (c + 1)) / double(c), ((H - pad * (rows + 1)) / double(rows) - band) / aspect);
        if (w > bestW) bestW = w, bestCols = c;
    }
    const int tileW = std::max(120, int(bestW)), tileH = int(tileW * aspect);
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
        p.fillRect(r, Qt::white);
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
        const QString name = nameOf(t[size_t(i)]);
        p.drawText(QRect(r.left(), r.bottom() + 4, tileW, 18), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(name, Qt::ElideRight, tileW));
        f.setBold(false);
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(pic.kind == u"live" ? QColor(170, 30, 30) : QColor(120, 120, 120));
        QStringList sub;
        if (t[size_t(i)] == currentId() && tuned() && pic.kind != u"live") sub << qtr("tuned: press Preview");  // card 65F
        if (pic.kind == u"live") sub << pic.note;
        else if (pic.kind == u"ready") sub << qtr("on the slab");
        else if (pic.kind == u"stale") sub << pic.note;
        if (!pic.fit.isEmpty()) sub << pic.fit;
        p.drawText(QRect(r.left(), r.bottom() + 22, tileW, 16), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(sub.join(QStringLiteral(" · ")), Qt::ElideRight, tileW));
    }
    p.end();
    m_boardImage = img;
    m_picture->setPixmap(QPixmap::fromImage(img));
    QStringList msg;
    msg << qtr("%1 styles side by side (nothing is added to the model until you build)", n);
    if (live) msg << qtr("%1 made on your masses", live);
    if (stale) msg << qtr("%1 pictures older than their style", stale);
    if (none) msg << qtr("%1 without a picture", none);
    if (!m_running) m_status->setText(msg.join(QStringLiteral(" · ")));
}

void ArchStyleWindow::previewCurrent()
{
    QTreeWidgetItem* it = m_tree->currentItem();
    if (m_running || !it || it->data(0, kIdRole).toString().isEmpty() || !m_hooks.masses) return;
    const std::string id = it->data(0, kIdRole).toString().toStdString();
    const Masses ms = m_hooks.masses();
    if (ms.list.empty()) {
        m_status->setText(ms.error.isEmpty() ? qtr("Nothing to build on: select closed solids in the model.") : ms.error);
        return;
    }
    if (m_thread.joinable()) m_thread.join();  // the run before, finished
    // The style must be ticked to be seen: tick it (the first unticked place).
    if (it->checkState(0) != Qt::Checked && int(ticked().size()) < kMaxTicked) {
        m_filling = true;
        it->setCheckState(0, Qt::Checked);
        m_filling = false;
    }
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    m_running = true;
    m_runId = id;
    const int gen = ++m_runGeneration;
    static const char* kDetail[] = {"simple", "full", "mass"};
    const std::string detail = kDetail[std::clamp(m_detail->currentIndex(), 0, 2)];
    const bool plan = m_view->currentIndex() == 1;
    m_progress->setRange(0, 0);
    m_progressLabel->setText(qtr("Building %1 on %2...", nameOf(id), ms.what));
    m_progressRow->show();
    m_masses->setText(qtr("Preview: %1, %2 detail. The other styles show their ready-made pictures on the slab.", ms.what, m_detail->currentText().toLower()));
    m_status->setText(qtr("Building %1 on %2 (nothing is added to the model).", nameOf(id), ms.what));
    currentChanged();
    auto cancel = m_cancel;
    const QString what = ms.what;
    const std::string typology = regroup() ? "regroup" : "keep";  // card 65C
    // Card 65F: a tuned style goes to the preview as its JSON (built here, the window's thread only reads it).
    std::string token = id;
    const QString tune = QString::fromStdString(composedOptions());
    QString tuneWords;
    if (tuned()) {
        st::Json composed;
        std::string why;
        if (!st::compose(composedOf(id, m_mixWith, m_mixWeight, m_work, m_strength), composed, why)) {
            m_running = false;
            m_progressRow->hide();
            currentChanged();
            m_status->setText(qtr("%1 was not built: %2", nameOf(id), QString::fromStdString(why)));
            return;
        }
        token = dn::json::write(composed);
        tuneWords = tuneParts().join(QStringLiteral(", "));
    }
    m_thread = std::thread([this, id, token, ms, detail, plan, gen, cancel, what, typology, tune, tuneWords] {
        const auto t0 = std::chrono::steady_clock::now();
        pv::Tile t = pv::makeTileOn(token, ms.list, ms.unitsPerMetre, detail, false, cancel.get(), typology);
        auto sheet = std::make_shared<dn::DiagramSheet>();  // drawn here (hidden lines take a while); painted by the window
        QString fit, why;
        if (t.ok && !cancel->load()) {
            QMetaObject::invokeMethod(
                this, [this, gen] {
                    if (gen == m_runGeneration && m_running) m_progressLabel->setText(qtr("Drawing %1...", nameOf(m_runId)));
                },
                Qt::QueuedConnection);
            if (plan) t.request.view.kind = dn::DiagramViewKind::Plan;
            if (!cancel->load()) *sheet = dn::buildDiagram(t.request);
            if (t.fit.total()) fit = qtr("%1 of %2 traits", t.fit.passed, t.fit.total());
        } else {
            why = QString::fromStdString(t.why);
        }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const QString note = tuneWords.isEmpty() ? qtr("on %1", what) : qtr("on %1, %2", what, tuneWords);
        QMetaObject::invokeMethod(
            this,
            [this, gen, id, sheet, fit, note, why, seconds, tune] {
                previewFinished(gen, id, sheet, fit, note, why, seconds);
                if (auto it = m_live.find(id); it != m_live.end() && gen == m_runGeneration) it->second.tune = tune;  // card 65F
            },
            Qt::QueuedConnection);
    });
}

void ArchStyleWindow::cancelPreview()
{
    if (!m_running) return;
    if (m_cancel) m_cancel->store(true);
    // The window answers at once; the thread stops at its next check and its answer is dropped.
    ++m_runGeneration;
    m_running = false;
    m_progressRow->hide();
    m_status->setText(qtr("Cancelled: nothing was added to the model."));
    currentChanged();
}

void ArchStyleWindow::previewFinished(int generation, const std::string& id, std::shared_ptr<dn::DiagramSheet> sheet, QString fit, QString note, QString why,
                                      double seconds)
{
    if (generation != m_runGeneration) return;  // cancelled
    m_running = false;
    m_progressRow->hide();
    currentChanged();
    const QImage image = sheet && !sheet->tiles.empty() ? diagramImage(*sheet, pv::kPreviewScale) : QImage();
    if (!why.isEmpty() || image.isNull()) {
        m_status->setText(qtr("%1 was not built: %2", nameOf(id), why.isEmpty() ? qtr("nothing made") : why));
        return;
    }
    Picture p;
    p.image = image;
    p.kind = QStringLiteral("live");
    p.fit = fit;
    p.note = note;
    m_live[id] = p;
    refreshBoard();
    m_status->setText(qtr("%1 built %2 in %3 s (nothing was added to the model).", nameOf(id), note, QString::number(seconds, 'f', 1)));
}

QString ArchStyleWindow::status() const { return m_status->text(); }

void ArchStyleWindow::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    refreshBoard();
    // The splitter and the scroll area settle their sizes after this window's: drawn again once they have.
    QTimer::singleShot(0, this, [this] { refreshBoard(); });
}

void ArchStyleWindow::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    QTimer::singleShot(0, this, [this] { refreshBoard(); });
}

void ArchStyleWindow::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    // Back to the front after selecting other masses in the model: the pictures made on the old ones are dropped.
    if (e->type() == QEvent::ActivationChange && isActiveWindow() && m_hooks.selectionKey) {
        const QString now = m_hooks.selectionKey();
        if (now != m_selectionKey && !m_live.empty()) {
            m_live.clear();
            refreshBoard();
        }
        if (now != m_selectionKey) updateTypeWarning();  // card 65C: other masses, another fit
        m_selectionKey = now;
    }
}

void ArchStyleWindow::exportPng()
{
    if (m_boardImage.isNull()) return;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QString path = QFileDialog::getSaveFileName(this, qtr("Export"), dir + QStringLiteral("/styles.png"), qtr("PNG picture (*.png)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) != 0) path += QStringLiteral(".png");
    m_status->setText(m_boardImage.save(path) ? qtr("Written to %1", path) : qtr("%1 was not written", QFileInfo(path).fileName()));
}
