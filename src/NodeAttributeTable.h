// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 43A (docs/commands/nodes_attributes.md): the attribute table. A small window beside the node editor that lists,
// for the selected node's geometry, each point (or corner, face, edge, or the whole) as a row and each attribute as a
// column. The rows are drawn only as they come into view (a model, not widgets), so a million points open at once;
// a group chosen above shows only its elements; a column header sorts. Choosing a row marks that element in the
// viewports (highlight(), read by the main window's node preview).

#include <QWidget>

#include <memory>

#include "core/nodes/Attributes.h"
#include "core/nodes/NodeGraph.h"

class QComboBox;
class QLabel;
class QSpinBox;
class QTableView;
class AttrTableModel;
class AttrTableFilter;

class NodeAttributeTable : public QWidget {
    Q_OBJECT
public:
    explicit NodeAttributeTable(QWidget* parent = nullptr);
    ~NodeAttributeTable() override;

    // Shows the node's geometry (its outputs' geometries, the one `Geometry` picks); 0: nothing.
    void showNode(const dn::nodes::Graph& g, dn::nodes::NodeId id);
    dn::nodes::NodeId node() const { return m_node; }

    // The element chosen in the table (geometry null: none).
    struct Highlight {
        std::shared_ptr<const ON_Geometry> geometry;
        dn::nodes::attr::Domain domain = dn::nodes::attr::Domain::Point;
        int element = -1;
    };
    Highlight highlight() const { return m_highlight; }
    // The marks for a highlight: the element's outline (a face, an edge) or its point.
    static void highlightShape(const Highlight& h, std::vector<ON_Polyline>& lines, std::vector<ON_3dPoint>& points);

    // For tests and MCP: the rows shown (after the group filter), the columns, a cell's text.
    int rows() const;
    int columns() const;
    QString cell(int row, int column) const;
    QString header(int column) const;
    QTableView* view() const { return m_view; }
    QComboBox* domainBox() const { return m_domain; }
    QComboBox* groupBox() const { return m_group; }
    QSpinBox* geometryBox() const { return m_item; }
    void selectRow(int row);

signals:
    void highlightChanged();

private:
    void rebuild();
    void fillGroups();
    std::vector<std::shared_ptr<const ON_Geometry>> m_geoms;  // the node's geometries carrying attributes (or any)
    dn::nodes::NodeId m_node = 0;
    QLabel* m_title = nullptr;
    QComboBox* m_domain = nullptr;
    QComboBox* m_group = nullptr;
    QSpinBox* m_item = nullptr;
    QTableView* m_view = nullptr;
    AttrTableModel* m_model = nullptr;
    AttrTableFilter* m_filter = nullptr;
    Highlight m_highlight;
    bool m_filling = false;
};
