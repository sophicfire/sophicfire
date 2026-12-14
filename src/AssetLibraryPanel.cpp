// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71E: the Asset Library window's contents (AssetLibraryPanel.h).
#include "AssetLibraryPanel.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QSplitter>
#include <QTextBrowser>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>

#include "Language.h"

namespace as = dn::assets;

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }

bool chinese() { return dn::currentLanguage().startsWith(QLatin1String("zh")); }

// The grid: each item drags its asset's key.
class AssetGrid : public QListWidget {
public:
    using QListWidget::QListWidget;

protected:
    QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override
    {
        if (items.isEmpty()) return nullptr;
        auto* m = new QMimeData;
        const QString key = items.first()->data(Qt::UserRole).toString();
        m->setData(AssetLibraryPanel::mimeType(), key.toUtf8());
        m->setText(key);
        return m;
    }
    QStringList mimeTypes() const override { return {AssetLibraryPanel::mimeType(), QStringLiteral("text/plain")}; }
};

// A grey tile with the kind's first letter, while the thumbnail is not drawn yet (or the kind draws none).
QIcon placeholder(const QString& kind)
{
    QPixmap pm(96, 96);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(QColor(128, 128, 128, 60));
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(QRectF(6, 6, 84, 84), 10, 10);
    p.setPen(QColor(110, 110, 110));
    QFont f = p.font();
    f.setPixelSize(30);
    p.setFont(f);
    p.drawText(QRectF(6, 6, 84, 84), Qt::AlignCenter, kind.left(1).toUpper());
    return QIcon(pm);
}

QString kindLabel(const std::string& kind)
{
    const as::KindInfo* k = as::kind(kind);
    if (!k) return q(kind);
    return chinese() ? q(k->nameZh) : q(k->name);
}

}  // namespace

QString AssetLibraryPanel::mimeType() { return QStringLiteral("application/x-sophicfire-asset"); }

AssetLibraryPanel::AssetLibraryPanel(Hooks hooks, QWidget* parent) : QWidget(parent), m_h(std::move(hooks))
{
    setObjectName(QStringLiteral("assetLibraryPanel"));
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 6, 6, 6);
    outer->setSpacing(6);
    auto* top = new QHBoxLayout;
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("assetSearch"));
    m_search->setPlaceholderText(qtr("Search assets: names in Chinese or English, tags"));
    m_search->setClearButtonEnabled(true);
    m_source = new QComboBox(this);
    m_source->setObjectName(QStringLiteral("assetSource"));
    m_source->addItem(qtr("All sources"), QString());
    m_source->addItem(qtr("Built in"), QStringLiteral("builtin"));
    m_source->addItem(qtr("Mine"), QStringLiteral("user"));
    m_source->addItem(qtr("This document"), QStringLiteral("document"));
    top->addWidget(m_search, 1);
    top->addWidget(m_source);
    outer->addLayout(top);

    auto* split = new QSplitter(Qt::Horizontal, this);
    m_tree = new QTreeWidget(split);
    m_tree->setObjectName(QStringLiteral("assetCategories"));
    m_tree->setHeaderHidden(true);
    m_tree->setMinimumWidth(150);
    auto* right = new QSplitter(Qt::Vertical, split);
    m_grid = new AssetGrid(right);
    m_grid->setObjectName(QStringLiteral("assetGrid"));
    m_grid->setViewMode(QListView::IconMode);
    m_grid->setIconSize(QSize(96, 96));
    m_grid->setGridSize(QSize(118, 140));
    m_grid->setResizeMode(QListView::Adjust);
    m_grid->setMovement(QListView::Static);
    m_grid->setWordWrap(true);
    m_grid->setUniformItemSizes(true);
    m_grid->setDragEnabled(true);
    m_grid->setDragDropMode(QAbstractItemView::DragOnly);
    m_grid->setSelectionMode(QAbstractItemView::SingleSelection);
    m_grid->setContextMenuPolicy(Qt::CustomContextMenu);
    m_about = new QTextBrowser(right);
    m_about->setObjectName(QStringLiteral("assetAbout"));
    m_about->setPlaceholderText(qtr("Double-click an asset to read about it. Drag it onto a viewport to place it, or onto the node editor."));
    right->addWidget(m_grid);
    right->addWidget(m_about);
    right->setStretchFactor(0, 4);
    right->setStretchFactor(1, 1);
    split->addWidget(m_tree);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({170, 520});
    outer->addWidget(split, 1);
    m_count = new QLabel(this);
    m_count->setObjectName(QStringLiteral("assetCount"));
    outer->addWidget(m_count);

    m_thumbTimer = new QTimer(this);
    m_thumbTimer->setInterval(0);
    connect(m_thumbTimer, &QTimer::timeout, this, &AssetLibraryPanel::loadSomeThumbnails);
    connect(m_search, &QLineEdit::textChanged, this, [this] { fillGrid(); });
    connect(m_source, &QComboBox::currentIndexChanged, this, [this] { fillGrid(); });
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* it) {
        m_filter = it ? it->data(0, Qt::UserRole).toString() : QString();
        fillGrid();
    });
    connect(m_grid, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
        if (it) showDescription(it->data(Qt::UserRole).toString());
    });
    connect(m_grid, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* it) {
        if (!it) return;
        if (const as::Asset* a = m_lib.find(it->data(Qt::UserRole).toString().toStdString()))
            m_count->setText(q(as::listLine(*a)));
    });
    connect(m_grid, &QWidget::customContextMenuRequested, this, &AssetLibraryPanel::gridMenu);
    refresh();
}

QString AssetLibraryPanel::label(const as::Asset& a) const { return q(a.shownName(chinese())); }

void AssetLibraryPanel::refresh()
{
    if (m_h.load) m_lib = m_h.load();
    fillTree();
    fillGrid();
}

void AssetLibraryPanel::fillTree()
{
    const QString keep = m_filter;
    QSignalBlocker block(m_tree);
    m_tree->clear();
    auto* all = new QTreeWidgetItem(m_tree, {qtr("All assets (%1)", int(m_lib.assets.size()))});
    all->setData(0, Qt::UserRole, QString());
    QTreeWidgetItem* current = all;
    for (const as::KindInfo& k : as::kinds()) {
        int n = 0;
        for (const as::Asset& a : m_lib.assets) n += a.kind == k.id;
        const QString name = chinese() ? q(k.nameZh) : q(k.name);
        auto* item = new QTreeWidgetItem(m_tree, {k.waitsFor.empty() ? QStringLiteral("%1 (%2)").arg(name).arg(n)
                                                                     : qtr("%1 (comes with %2)", name, q(k.waitsFor))});
        item->setData(0, Qt::UserRole, q(k.id));
        if (!k.waitsFor.empty()) item->setForeground(0, palette().color(QPalette::Disabled, QPalette::Text));
        if (keep == q(k.id)) current = item;
        std::vector<std::pair<std::string, std::string>> cats;  // category, its Chinese
        for (const as::Asset& a : m_lib.assets)
            if (a.kind == k.id && std::find_if(cats.begin(), cats.end(), [&](const auto& c) { return c.first == a.category; }) == cats.end())
                cats.push_back({a.category, a.categoryZh});
        for (const auto& [cat, zh] : cats) {
            auto* c = new QTreeWidgetItem(item, {chinese() && !zh.empty() ? q(zh) : q(cat)});
            const QString path = q(k.id) + u'/' + q(cat);
            c->setData(0, Qt::UserRole, path);
            if (keep == path) current = c;
        }
        item->setExpanded(true);
    }
    // Kinds a record names that this version does not know.
    std::vector<std::string> other;
    for (const as::Asset& a : m_lib.assets)
        if (!as::kind(a.kind) && std::find(other.begin(), other.end(), a.kind) == other.end()) other.push_back(a.kind);
    for (const std::string& k : other) {
        auto* item = new QTreeWidgetItem(m_tree, {q(k)});
        item->setData(0, Qt::UserRole, q(k));
    }
    m_tree->setCurrentItem(current);
    m_filter = current->data(0, Qt::UserRole).toString();
}

void AssetLibraryPanel::fillGrid()
{
    const QString kindFilter = m_filter.section(u'/', 0, 0), catFilter = m_filter.contains(u'/') ? m_filter.section(u'/', 1) : QString();
    const auto hits = as::search(m_lib, m_search->text().toStdString(), kindFilter.toStdString(), m_source->currentData().toString().toStdString());
    QSignalBlocker block(m_grid);
    m_grid->clear();
    for (const as::Hit& h : hits) {
        const as::Asset& a = *h.asset;
        if (!catFilter.isEmpty() && q(a.category) != catFilter) continue;
        auto* it = new QListWidgetItem(label(a), m_grid);
        const QString key = q(a.key());
        it->setData(Qt::UserRole, key);
        const auto f = m_thumbFiles.find(key);
        it->setIcon(f != m_thumbFiles.end() && !f->second.isEmpty() ? QIcon(QPixmap(f->second)) : placeholder(kindLabel(a.kind)));
        QString tip = label(a) + u'\n' + kindLabel(a.kind) + QStringLiteral(" · ") + (chinese() && !a.categoryZh.empty() ? q(a.categoryZh) : q(a.category));
        if (a.origin == as::Source::User) tip += QStringLiteral(" · ") + qtr("Mine");
        else if (a.origin == as::Source::Document) tip += QStringLiteral(" · ") + qtr("This document");
        it->setToolTip(tip);
    }
    m_count->setText(qtr("%1 of %2 assets", m_grid->count(), int(m_lib.assets.size())));
    if (m_h.thumbnail) m_thumbTimer->start();
}

void AssetLibraryPanel::loadSomeThumbnails()
{
    int done = 0;
    for (int i = 0; i < m_grid->count() && done < 3; ++i) {
        QListWidgetItem* it = m_grid->item(i);
        const QString key = it->data(Qt::UserRole).toString();
        if (m_thumbFiles.count(key)) continue;
        const as::Asset* a = m_lib.find(key.toStdString());
        const QString file = a && m_h.thumbnail ? m_h.thumbnail(*a) : QString();
        m_thumbFiles[key] = file;
        if (!file.isEmpty()) it->setIcon(QIcon(QPixmap(file)));
        ++done;
    }
    if (!done) m_thumbTimer->stop();
}

void AssetLibraryPanel::loadThumbnails()
{
    m_thumbTimer->stop();
    for (int i = 0; i < m_grid->count(); ++i) {
        QListWidgetItem* it = m_grid->item(i);
        const QString key = it->data(Qt::UserRole).toString();
        if (!m_thumbFiles.count(key)) {
            const as::Asset* a = m_lib.find(key.toStdString());
            m_thumbFiles[key] = a && m_h.thumbnail ? m_h.thumbnail(*a) : QString();
        }
        if (!m_thumbFiles[key].isEmpty()) it->setIcon(QIcon(QPixmap(m_thumbFiles[key])));
    }
}

int AssetLibraryPanel::thumbnailsShown() const
{
    int n = 0;
    for (int i = 0; i < m_grid->count(); ++i) {
        const auto f = m_thumbFiles.find(m_grid->item(i)->data(Qt::UserRole).toString());
        n += f != m_thumbFiles.end() && !f->second.isEmpty();
    }
    return n;
}

void AssetLibraryPanel::setSearch(const QString& text) { m_search->setText(text); }

void AssetLibraryPanel::setSource(const QString& source)
{
    const int i = m_source->findData(source);
    if (i >= 0) m_source->setCurrentIndex(i);
}

void AssetLibraryPanel::setFilter(const QString& path)
{
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if ((*it)->data(0, Qt::UserRole).toString() == path) {
            m_tree->setCurrentItem(*it);
            return;
        }
}

QStringList AssetLibraryPanel::shownKeys() const
{
    QStringList out;
    for (int i = 0; i < m_grid->count(); ++i) out << m_grid->item(i)->data(Qt::UserRole).toString();
    return out;
}

void AssetLibraryPanel::showDescription(const QString& key)
{
    const as::Asset* a = m_lib.find(key.toStdString());
    if (!a) return;
    QString html = QStringLiteral("<b>%1</b>").arg(label(*a).toHtmlEscaped());
    const std::string other = chinese() ? a->name : a->nameZh;
    if (!other.empty() && q(other) != label(*a)) html += QStringLiteral(" · ") + q(other).toHtmlEscaped();
    html += QStringLiteral("<br><small>%1 · %2 · %3</small>")
                .arg(kindLabel(a->kind).toHtmlEscaped(), (chinese() && !a->categoryZh.empty() ? q(a->categoryZh) : q(a->category)).toHtmlEscaped(),
                     q(a->key()).toHtmlEscaped());
    const std::string first = chinese() ? (a->descriptionZh.empty() ? a->description : a->descriptionZh)
                                        : (a->description.empty() ? a->descriptionZh : a->description);
    if (!first.empty()) html += QStringLiteral("<p>%1</p>").arg(q(first).toHtmlEscaped());
    if (!a->tags.empty()) {
        QStringList t;
        for (const auto& s : a->tags) t << q(s);
        html += QStringLiteral("<p><small>%1 %2</small></p>").arg(qtr("Tags:"), t.join(QStringLiteral(", ")).toHtmlEscaped());
    }
    if (const as::KindInfo* k = as::kind(a->kind))
        html += QStringLiteral("<p><small>%1 %2</small></p>")
                    .arg(qtr("Placing:"), (k->waitsFor.empty() ? q(k->howPlaced) : qtr("comes with %1", q(k->waitsFor))).toHtmlEscaped());
    html += QStringLiteral("<p><small>%1 %2 · %3 %4</small></p>")
                .arg(qtr("Author:"), q(a->author).toHtmlEscaped(), qtr("Source:"), q(a->source).toHtmlEscaped());
    m_about->setHtml(html);
    m_about->show();
}

QString AssetLibraryPanel::descriptionText() const { return m_about->toPlainText(); }

void AssetLibraryPanel::gridMenu(const QPoint& at)
{
    QMenu menu(this);
    QListWidgetItem* it = m_grid->itemAt(at);
    if (it) {
        const QString key = it->data(Qt::UserRole).toString();
        menu.addAction(qtr("About This Asset"), this, [this, key] { showDescription(key); });
        if (m_h.placeOnSelection) menu.addAction(qtr("Place on the Selected Object"), this, [this, key] { m_h.placeOnSelection(key); });
        // Card 77K: the user's own assets can be renamed or taken out (their files kept in the "removed" subfolder).
        if (key.startsWith(QStringLiteral("user:"))) {
            if (m_h.rename)
                menu.addAction(qtr("Rename..."), this, [this, key] {
                    const QString name = QInputDialog::getText(this, qtr("Rename Asset"), qtr("Name:"));
                    if (!name.trimmed().isEmpty()) m_h.rename(key, name.trimmed(), QString());
                });
            if (m_h.remove)
                menu.addAction(qtr("Remove from Library"), this, [this, key] {
                    if (QMessageBox::question(this, qtr("Remove Asset"),
                                              qtr("Take this asset out of your library? Its files are moved to the assets folder's \"removed\" subfolder, not deleted.")) ==
                        QMessageBox::Yes)
                        m_h.remove(key);
                });
        }
        menu.addSeparator();
    }
    if (m_h.saveSelection) menu.addAction(qtr("Save Selection as Asset..."), this, [this] { m_h.saveSelection(); });
    menu.addAction(qtr("Refresh"), this, [this] { refresh(); });
    menu.exec(m_grid->viewport()->mapToGlobal(at));
}
