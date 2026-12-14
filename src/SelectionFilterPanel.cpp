// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SelectionFilterPanel.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/SelectionFilter.h"
#include "Language.h"

namespace {
// What the panel shows for a kind (the typed names run words together).
QString shown(const char* name)
{
    const QString n = QString::fromLatin1(name);
    if (n == u"Points") return qtr("Points");
    if (n == u"Curves") return qtr("Curves");
    if (n == u"Surfaces") return qtr("Surfaces");
    if (n == u"Polysurfaces") return qtr("Polysurfaces");
    if (n == u"Meshes") return qtr("Meshes");
    if (n == u"Annotations") return qtr("Annotations");
    if (n == u"Lights") return qtr("Lights");
    if (n == u"Blocks") return qtr("Blocks");
    if (n == u"ControlPoints") return qtr("Control points");
    if (n == u"SubD") return qtr("SubD");
    if (n == u"ClippingPlanes") return qtr("Clipping planes");
    if (n == u"Others") return qtr("Others");
    if (n == u"Vertices") return qtr("Vertices");
    if (n == u"Edges") return qtr("Edges");
    if (n == u"Faces") return qtr("Faces");
    return n;
}
}  // namespace

SelectionFilterPanel::SelectionFilterPanel(std::function<unsigned()> get, std::function<void(unsigned)> set, QWidget* parent)
    : QFrame(parent, Qt::Popup), m_get(std::move(get)), m_set(std::move(set))
{
    setFrameShape(QFrame::StyledPanel);
    setObjectName(QStringLiteral("SelectionFilterPanel"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(10, 8, 10, 8);
    auto* title = new QLabel(qtr("Selection filter: kinds that can be picked"), this);
    title->setStyleSheet(QStringLiteral("font-weight: bold;"));
    v->addWidget(title);
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(14);
    int i = 0;
    for (const dn::FilterKind& k : dn::filterKinds()) {
        auto* box = new QCheckBox(shown(k.name), this);
        box->setObjectName(QString::fromLatin1(k.name));
        const unsigned bit = k.bit;
        connect(box, &QCheckBox::toggled, this, [this, bit](bool on) {
            const unsigned f = m_get();
            const unsigned next = on ? (f | bit) : (f & ~bit);
            if (next != f) m_set(next);
        });
        grid->addWidget(box, i / 2, i % 2);
        m_boxes.emplace_back(bit, box);
        ++i;
    }
    v->addLayout(grid);
    auto* row = new QHBoxLayout;
    auto* all = new QPushButton(qtr("All"), this);
    all->setToolTip(qtr("Every kind can be picked (SelectionFilterNone)"));
    auto* none = new QPushButton(qtr("None"), this);
    none->setToolTip(qtr("No kind ticked: tick the ones to pick"));
    connect(all, &QPushButton::clicked, this, [this] {
        m_set(dn::kFilterAll);
        refresh();
    });
    connect(none, &QPushButton::clicked, this, [this] {
        unsigned f = m_get();
        for (const auto& [bit, box] : m_boxes) f &= ~bit;
        m_set(f);
        refresh();
    });
    row->addWidget(all);
    row->addWidget(none);
    row->addStretch(1);
    v->addLayout(row);
    refresh();
}

void SelectionFilterPanel::refresh()
{
    const unsigned f = m_get();
    for (const auto& [bit, box] : m_boxes) {
        const QSignalBlocker quiet(box);
        box->setChecked(f & bit);
    }
}

bool SelectionFilterPanel::toggle(const QString& kind)
{
    for (const auto& [bit, box] : m_boxes)
        if (box->objectName().compare(kind, Qt::CaseInsensitive) == 0) {
            box->click();
            return true;
        }
    return false;
}

bool SelectionFilterPanel::isOn(const QString& kind) const
{
    for (const auto& [bit, box] : m_boxes)
        if (box->objectName().compare(kind, Qt::CaseInsensitive) == 0) return box->isChecked();
    return false;
}
