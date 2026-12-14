// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "NamedViewsPanel.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QToolButton>
#include <QVBoxLayout>

#include "PlaceholderIcon.h"
#include "Language.h"
#include "core/NamedViews.h"

namespace {
const QSize kThumb(96, 64);

// A picture fitted into the thumbnail's box on a light ground (a view without one gets a plain box).
QIcon thumbnailIcon(const std::vector<unsigned char>& png)
{
    QPixmap box(kThumb);
    box.fill(QColor(236, 238, 241));
    QPixmap picture;
    if (!png.empty() && picture.loadFromData(png.data(), uint(png.size()), "PNG")) {
        const QPixmap fitted = picture.scaled(kThumb, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QPainter p(&box);
        p.drawPixmap((kThumb.width() - fitted.width()) / 2, (kThumb.height() - fitted.height()) / 2, fitted);
    }
    QPainter p(&box);
    p.setPen(QColor(170, 174, 180));
    p.drawRect(box.rect().adjusted(0, 0, -1, -1));
    return QIcon(box);
}
}  // namespace

NamedViewsPanel::NamedViewsPanel(dn::Document& doc, Kind kind, Hooks hooks, QWidget* parent)
    : QWidget(parent), m_doc(doc), m_kind(kind), m_hooks(std::move(hooks))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    auto* title = new QLabel(kind == Kind::Views ? qtr("Named Views") : qtr("Named CPlanes"), this);
    QFont f = title->font();
    f.setBold(true);
    title->setFont(f);
    layout->addWidget(title);
    auto* buttons = new QHBoxLayout;
    auto button = [&](const QString& text, const QString& tip, std::function<void()> act) {
        auto* b = new QToolButton(this);
        b->setText(text);
        b->setToolTip(tip);
        connect(b, &QToolButton::clicked, this, [act] { act(); });
        buttons->addWidget(b);
    };
    button(qtr("Save"), kind == Kind::Views ? qtr("Save the active viewport's view") : qtr("Save the active viewport's CPlane"),
           [this] {
               if (m_hooks.save) m_hooks.save();
           });
    button(qtr("Restore"), qtr("Restore the one picked"), [this] { restore(m_list->currentRow()); });
    button(qtr("Delete"), qtr("Delete the one picked"), [this] { remove(m_list->currentRow()); });
    if (kind == Kind::CPlanes)
        button(qtr("Import"), qtr("Import the named CPlanes of another 3dm file"), [this] {
            if (m_hooks.import) m_hooks.import();
        });
    buttons->addStretch(1);
    layout->addLayout(buttons);
    m_list = new QListWidget(this);
    if (kind == Kind::Views) {
        m_list->setIconSize(kThumb);
        m_list->setSpacing(2);
    }
    m_list->setEditTriggers(QAbstractItemView::EditKeyPressed);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    layout->addWidget(m_list, 1);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) { restore(m_list->row(item)); });
    connect(m_list, &QWidget::customContextMenuRequested, this, &NamedViewsPanel::menuAt);
    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (m_building) return;
        const int i = m_list->row(item);
        if (!rename(i, item->text().trimmed())) {
            const QSignalBlocker block(m_list);
            item->setText(nameAt(i));
        }
    });
    rebuild();
}

int NamedViewsPanel::count() const
{
    return m_kind == Kind::Views ? int(m_doc.namedViews().size()) : int(m_doc.namedCPlanes().size());
}

QString NamedViewsPanel::nameAt(int i) const
{
    if (i < 0 || i >= count()) return {};
    return QString::fromStdString(m_kind == Kind::Views ? m_doc.namedViews()[size_t(i)].name : m_doc.namedCPlanes()[size_t(i)].first);
}

void NamedViewsPanel::refresh()
{
    QStringList names;
    std::vector<size_t> images;
    for (int i = 0; i < count(); ++i) names << nameAt(i);
    if (m_kind == Kind::Views)
        for (const auto& v : m_doc.namedViews()) images.push_back(v.thumbnail.size());
    if (names != m_shown || images != m_shownImages) rebuild();
}

void NamedViewsPanel::rebuild()
{
    m_building = true;
    const int row = m_list->currentRow();
    m_list->clear();
    m_shown.clear();
    m_shownImages.clear();
    const QIcon plane = PlaceholderIcon::hasArtwork(QStringLiteral("view.named_cplane.select"))
                            ? PlaceholderIcon::forCommand(QStringLiteral("view.named_cplane.select"), QStringLiteral("NamedCPlane"), true)
                            : QIcon();
    for (int i = 0; i < count(); ++i) {
        auto* item = new QListWidgetItem(nameAt(i), m_list);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
        if (m_kind == Kind::Views) {
            item->setIcon(thumbnailIcon(m_doc.namedViews()[size_t(i)].thumbnail));
            m_shownImages.push_back(m_doc.namedViews()[size_t(i)].thumbnail.size());
        } else {
            item->setIcon(plane);
        }
        m_shown << nameAt(i);
    }
    if (row >= 0 && row < m_list->count()) m_list->setCurrentRow(row);
    m_building = false;
}

void NamedViewsPanel::edit(const char* what, const std::function<void()>& change)
{
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo(what);
    change();
    if (own) m_doc.endUndo();
    refresh();
}

void NamedViewsPanel::restore(int i)
{
    if (i < 0 || i >= count()) return;
    if (m_kind == Kind::Views) {
        if (m_hooks.restoreView) m_hooks.restoreView(m_doc.namedViews()[size_t(i)].view);
    } else if (m_hooks.restoreCPlane) {
        m_hooks.restoreCPlane(m_doc.namedCPlanes()[size_t(i)].second);
    }
    if (m_hooks.say) m_hooks.say(m_kind == Kind::Views ? qtr("View \"%1\" restored.", nameAt(i)) : qtr("CPlane \"%1\" restored.", nameAt(i)));
}

void NamedViewsPanel::update(int i)
{
    if (i < 0 || i >= count()) return;
    if (m_kind == Kind::Views) {
        auto list = m_doc.namedViews();
        dn::NamedView& v = list[size_t(i)];
        ON_3dmView now;
        std::vector<unsigned char> png;
        if (!m_hooks.currentView || !m_hooks.currentView(v.name, now, png)) return;
        const ON_UUID id = v.view.m_vp.ViewportId();
        v.view = now;
        v.view.m_name = ON_wString(v.name.c_str());
        v.view.m_vp.ChangeViewportId(id);
        v.thumbnail = std::move(png);
        edit("NamedView", [&] { m_doc.setNamedViews(std::move(list)); });
    } else if (m_hooks.currentCPlane) {
        const ON_Plane p = m_hooks.currentCPlane();
        edit("NamedCPlane", [&] { m_doc.saveCPlane(nameAt(i).toStdString(), p); });
    }
    if (m_hooks.say) m_hooks.say(qtr("\"%1\" updated.", nameAt(i)));
}

bool NamedViewsPanel::rename(int i, const QString& name)
{
    if (i < 0 || i >= count() || name.isEmpty()) return false;
    const std::string n = name.toStdString();
    for (int k = 0; k < count(); ++k)
        if (k != i && nameAt(k).compare(name, Qt::CaseInsensitive) == 0) {
            if (m_hooks.say) m_hooks.say(qtr("Another one is named \"%1\".", name));
            return false;
        }
    if (nameAt(i) == name) return true;
    if (m_kind == Kind::Views) {
        auto list = m_doc.namedViews();
        list[size_t(i)].name = n;
        list[size_t(i)].view.m_name = ON_wString(n.c_str());
        edit("NamedView", [&] { m_doc.setNamedViews(std::move(list)); });
    } else {
        auto list = m_doc.namedCPlanes();
        list[size_t(i)].first = n;
        edit("NamedCPlane", [&] { m_doc.setNamedCPlanes(std::move(list)); });
    }
    return true;
}

void NamedViewsPanel::remove(int i)
{
    if (i < 0 || i >= count()) return;
    if (m_kind == Kind::Views) {
        auto list = m_doc.namedViews();
        list.erase(list.begin() + i);
        edit("NamedView", [&] { m_doc.setNamedViews(std::move(list)); });
    } else {
        auto list = m_doc.namedCPlanes();
        list.erase(list.begin() + i);
        edit("NamedCPlane", [&] { m_doc.setNamedCPlanes(std::move(list)); });
    }
}

void NamedViewsPanel::menuAt(const QPoint& at)
{
    QListWidgetItem* item = m_list->itemAt(at);
    if (!item) return;
    const int i = m_list->row(item);
    QMenu menu(this);
    menu.addAction(qtr("Restore"), this, [this, i] { restore(i); });
    menu.addAction(qtr("Update"), this, [this, i] { update(i); });
    menu.addAction(qtr("Rename"), this, [this, item] { m_list->editItem(item); });
    menu.addAction(qtr("Delete"), this, [this, i] { remove(i); });
    menu.exec(m_list->viewport()->mapToGlobal(at));
}
