// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 43A: the attribute table (NodeAttributeTable.h, docs/commands/nodes_attributes.md).
#include "NodeAttributeTable.h"

#include <QAbstractTableModel>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QSortFilterProxyModel>
#include <QSpinBox>
#include <QTableView>
#include <QVBoxLayout>

#include "Language.h"

using namespace dn::nodes;
namespace at = dn::nodes::attr;

namespace {

QString numberText(double v) { return QString::number(v, 'g', 7); }

}  // namespace

// The rows: the elements of one domain; the columns: the element's number, then each attribute of that domain.
class AttrTableModel : public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;
    void set(std::shared_ptr<const ON_Geometry> g, at::AttrPtr a, at::Domain d)
    {
        beginResetModel();
        m_geom = std::move(g);
        m_attrs = std::move(a);
        m_domain = d;
        m_cols.clear();
        m_rows = m_geom ? at::elementCount(*m_geom, d) : 0;
        if (m_attrs)
            for (const at::ColumnPtr& c : m_attrs->columns)
                if (c->domain == d && c->size() == m_rows) m_cols.push_back(c.get());
        endResetModel();
    }
    int rowCount(const QModelIndex& p = {}) const override { return p.isValid() ? 0 : int(m_rows); }
    int columnCount(const QModelIndex& p = {}) const override { return p.isValid() ? 0 : 1 + int(m_cols.size()); }
    QVariant data(const QModelIndex& i, int role) const override
    {
        if (!i.isValid() || size_t(i.row()) >= m_rows) return {};
        const size_t r = size_t(i.row());
        if (i.column() == 0) return role == Qt::DisplayRole || role == Qt::UserRole ? QVariant(qlonglong(r)) : QVariant();
        const at::Column* c = m_cols[size_t(i.column() - 1)];
        if (role == Qt::UserRole) {  // what sorting compares
            if (c->type == at::AType::Text) return QString::fromStdString(c->txt[r]);
            return c->numberAt(r);
        }
        if (role == Qt::TextAlignmentRole) return c->type == at::AType::Text ? int(Qt::AlignLeft | Qt::AlignVCenter) : int(Qt::AlignRight | Qt::AlignVCenter);
        if (role == Qt::DecorationRole && c->type == at::AType::Colour) {
            const ON_Color& k = c->col[r];
            return QColor(k.Red(), k.Green(), k.Blue());
        }
        if (role != Qt::DisplayRole) return {};
        switch (c->type) {
        case at::AType::Number: return numberText(c->num[r]);
        case at::AType::Integer: return QString::number(c->ints[r]);
        case at::AType::Vector: return QStringLiteral("%1, %2, %3").arg(numberText(c->vec[r].x), numberText(c->vec[r].y), numberText(c->vec[r].z));
        case at::AType::Text: return QString::fromStdString(c->txt[r]);
        case at::AType::Colour: return QString::fromStdString(dn::nodes::colourText(c->col[r]));
        case at::AType::Flag: return c->flag[r] ? QStringLiteral("1") : QStringLiteral("0");
        }
        return {};
    }
    QVariant headerData(int s, Qt::Orientation o, int role) const override
    {
        if (o != Qt::Horizontal || role != Qt::DisplayRole) return {};
        if (s == 0) return QStringLiteral("#");
        if (size_t(s - 1) >= m_cols.size()) return {};
        const at::Column* c = m_cols[size_t(s - 1)];
        return QStringLiteral("%1 (%2)").arg(QString::fromStdString(c->name), qtr(at::typeWord(c->type)));
    }
    const ON_Geometry* geometry() const { return m_geom.get(); }
    std::shared_ptr<const ON_Geometry> geometryPtr() const { return m_geom; }
    at::Domain domain() const { return m_domain; }

private:
    std::shared_ptr<const ON_Geometry> m_geom;
    at::AttrPtr m_attrs;
    at::Domain m_domain = at::Domain::Point;
    size_t m_rows = 0;
    std::vector<const at::Column*> m_cols;
};

// Only the rows in the chosen group; sorting by the numbers (or text) themselves.
class AttrTableFilter : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    void setGroup(const std::vector<unsigned char>* flags)
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        beginFilterChange();
#endif
        m_flags = flags ? *flags : std::vector<unsigned char>();
        m_on = flags != nullptr;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
        invalidateRowsFilter();
#endif
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex&) const override { return !m_on || (size_t(row) < m_flags.size() && m_flags[size_t(row)]); }

private:
    std::vector<unsigned char> m_flags;
    bool m_on = false;
};

NodeAttributeTable::NodeAttributeTable(QWidget* parent) : QWidget(parent, Qt::Tool)
{
    setObjectName(QStringLiteral("nodeAttributeTable"));
    setWindowTitle(qtr("Attribute Table"));
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(8, 8, 8, 8);
    m_title = new QLabel(this);
    m_title->setWordWrap(true);
    lay->addWidget(m_title);
    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(qtr("Geometry"), this));
    m_item = new QSpinBox(this);
    m_item->setRange(0, 0);
    m_item->setObjectName(QStringLiteral("attrTableItem"));
    row->addWidget(m_item);
    row->addSpacing(8);
    row->addWidget(new QLabel(qtr("Elements"), this));
    m_domain = new QComboBox(this);
    m_domain->setObjectName(QStringLiteral("attrTableDomain"));
    for (at::Domain d : {at::Domain::Point, at::Domain::Vertex, at::Domain::Face, at::Domain::Edge, at::Domain::Detail})
        m_domain->addItem(qtr(at::domainWord(d)), int(d));
    row->addWidget(m_domain);
    row->addSpacing(8);
    row->addWidget(new QLabel(qtr("Group"), this));
    m_group = new QComboBox(this);
    m_group->setObjectName(QStringLiteral("attrTableGroup"));
    row->addWidget(m_group, 1);
    lay->addLayout(row);
    m_model = new AttrTableModel(this);
    m_filter = new AttrTableFilter(this);
    m_filter->setSourceModel(m_model);
    m_filter->setSortRole(Qt::UserRole);
    m_view = new QTableView(this);
    m_view->setObjectName(QStringLiteral("attrTableView"));
    m_view->setModel(m_filter);
    m_view->setSortingEnabled(true);
    m_view->sortByColumn(0, Qt::AscendingOrder);
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setSelectionMode(QAbstractItemView::SingleSelection);
    m_view->verticalHeader()->hide();
    m_view->verticalHeader()->setDefaultSectionSize(20);
    m_view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_view->horizontalHeader()->setStretchLastSection(true);
    m_view->setAlternatingRowColors(true);
    lay->addWidget(m_view, 1);
    resize(520, 420);

    connect(m_item, &QSpinBox::valueChanged, this, [this] {
        if (!m_filling) rebuild();
    });
    connect(m_domain, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_filling) rebuild();
    });
    connect(m_group, &QComboBox::currentIndexChanged, this, [this] {
        if (m_filling) return;
        const QString name = m_group->currentData().toString();
        at::AttrPtr a = m_model->geometryPtr() ? at::attributesOf(m_model->geometryPtr()) : nullptr;
        const at::Column* c = a && !name.isEmpty() ? a->find(name.toStdString()) : nullptr;
        m_filter->setGroup(c && c->isGroup() ? &c->flag : nullptr);
    });
    connect(m_view->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this](const QModelIndex& cur) {
        const QModelIndex src = m_filter->mapToSource(cur);
        m_highlight = {};
        if (src.isValid() && m_model->geometryPtr()) {
            m_highlight.geometry = m_model->geometryPtr();
            m_highlight.domain = m_model->domain();
            m_highlight.element = src.row();
        }
        emit highlightChanged();
    });
}

NodeAttributeTable::~NodeAttributeTable() = default;

void NodeAttributeTable::showNode(const Graph& g, NodeId id)
{
    std::vector<std::shared_ptr<const ON_Geometry>> geoms, attributed;
    if (const NodeState* s = id ? g.state(id) : nullptr)
        for (const Data& d : s->outputs)
            for (const Value& v : d)
                if (const auto* p = v.asGeometry(); p && *p) {
                    geoms.push_back(*p);
                    if (const at::AttrPtr a = at::attributesOf(*p); a && !a->empty()) attributed.push_back(*p);
                }
    const bool sameNode = id == m_node;
    m_node = id;
    m_geoms = attributed.empty() ? geoms : attributed;
    const Node* n = id ? g.node(id) : nullptr;
    const NodeKind* k = id ? g.kindOf(id) : nullptr;
    if (!n || !k) m_title->setText(qtr("Select a node whose result is geometry."));
    else if (m_geoms.empty()) m_title->setText(qtr("%1 gives no geometry (yet).", qtr(k->name.c_str())));
    else
        m_title->setText(attributed.empty() ? qtr("%1: %2 geometries, no attributes", qtr(k->name.c_str()), QString::number(m_geoms.size()))
                                            : qtr("%1: %2 geometries with attributes", qtr(k->name.c_str()), QString::number(m_geoms.size())));
    m_filling = true;
    m_item->setRange(0, std::max(0, int(m_geoms.size()) - 1));
    if (!sameNode) m_item->setValue(0);
    // The domain: where its attributes are, when the one chosen has none (a new node).
    if (!sameNode && !m_geoms.empty())
        if (const at::AttrPtr a = at::attributesOf(m_geoms[size_t(m_item->value())]); a && !a->empty()) {
            const at::Domain cur = at::Domain(m_domain->currentData().toInt());
            if (std::none_of(a->columns.begin(), a->columns.end(), [&](const at::ColumnPtr& c) { return c->domain == cur; }))
                m_domain->setCurrentIndex(m_domain->findData(int(a->columns.front()->domain)));
        }
    m_filling = false;
    rebuild();
}

void NodeAttributeTable::fillGroups()
{
    const QString was = m_group->currentData().toString();
    m_filling = true;
    m_group->clear();
    m_group->addItem(qtr("All"), QString());
    const at::AttrPtr a = m_model->geometryPtr() ? at::attributesOf(m_model->geometryPtr()) : nullptr;
    if (a)
        for (const at::ColumnPtr& c : a->columns)
            if (c->isGroup() && c->domain == m_model->domain()) m_group->addItem(QString::fromStdString(c->name), QString::fromStdString(c->name));
    const int keep = m_group->findData(was);
    m_group->setCurrentIndex(keep >= 0 ? keep : 0);
    m_filling = false;
    const at::Column* c = a && keep > 0 ? a->find(was.toStdString()) : nullptr;
    m_filter->setGroup(c && c->isGroup() ? &c->flag : nullptr);
}

void NodeAttributeTable::rebuild()
{
    const size_t i = size_t(std::max(0, m_item->value()));
    std::shared_ptr<const ON_Geometry> g = i < m_geoms.size() ? m_geoms[i] : nullptr;
    const at::Domain d = at::Domain(m_domain->currentData().toInt());
    const bool same = g && g == m_model->geometryPtr() && d == m_model->domain();
    const int keepRow = same ? m_highlight.element : -1;
    m_model->set(g, g ? at::attributesOf(g) : nullptr, d);
    fillGroups();
    if (keepRow >= 0) selectRow(int(m_filter->mapFromSource(m_model->index(keepRow, 0)).row()));
    else if (m_highlight.geometry) {
        m_highlight = {};
        emit highlightChanged();
    }
}

int NodeAttributeTable::rows() const { return m_filter->rowCount(); }
int NodeAttributeTable::columns() const { return m_filter->columnCount(); }
QString NodeAttributeTable::cell(int row, int column) const { return m_filter->index(row, column).data().toString(); }
QString NodeAttributeTable::header(int column) const { return m_filter->headerData(column, Qt::Horizontal).toString(); }

void NodeAttributeTable::selectRow(int row)
{
    if (row < 0 || row >= m_filter->rowCount()) return;
    m_view->setCurrentIndex(m_filter->index(row, 0));
    m_view->scrollTo(m_filter->index(row, 0));
}

void NodeAttributeTable::highlightShape(const Highlight& h, std::vector<ON_Polyline>& lines, std::vector<ON_3dPoint>& points)
{
    if (!h.geometry || h.element < 0) return;
    const ON_Geometry& g = *h.geometry;
    if (h.domain == at::Domain::Face || h.domain == at::Domain::Edge) {
        const auto pts = at::elementPoints(g, h.domain);
        const auto where = at::elementPositions(g, at::Domain::Point);
        if (size_t(h.element) >= pts.size()) return;
        ON_Polyline pl;
        for (int p : pts[size_t(h.element)])
            if (p >= 0 && size_t(p) < where.size()) pl.Append(where[size_t(p)]);
        if (h.domain == at::Domain::Face && pl.Count() > 2) pl.Append(pl[0]);
        if (pl.Count() >= 2) lines.push_back(pl);
        points.push_back(at::elementPositions(g, h.domain)[size_t(h.element)]);
        return;
    }
    const auto where = at::elementPositions(g, h.domain);
    if (size_t(h.element) < where.size()) points.push_back(where[size_t(h.element)]);
}
