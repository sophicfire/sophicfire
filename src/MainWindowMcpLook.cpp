// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39M2a (docs/commands/batch39_plan.md): the control channel's `look`, what is on screen besides the model. MCP's
// bridge reads it before and after a call and says what changed (McpLook.h): the selection's counts, each viewport's
// display mode and camera, which viewports are shown and which is active, the side panel shown, the windows open.
// Read only.

#include <algorithm>
#include <functional>
#include <string>

#include <QApplication>
#include <QJsonArray>
#include <QRegularExpression>
#include <QScrollArea>
#include <QStackedWidget>

#include "MainWindow.h"
#include "NodeEditor.h"
#include "ViewportWidget.h"
#include "core/nodes/NodeValue.h"

namespace {

// A side panel's name as a person reads it: the panel strip's button for it, else its object name ("macroEditorPanel":
// "Macro Editor"), else its class's ("LayersPanel": "Layers").
QString panelName(QStackedWidget* stack)
{
    QWidget* w = stack ? stack->currentWidget() : nullptr;
    if (!w) return {};
    // The strip's first six buttons are the first six panels (MainWindow::buildLayersPanel), plain widgets without names.
    static const char* const first[] = {"Layers", "Properties", "Named Views", "Named CPlanes", "Blocks", "Annotation Styles"};
    const int index = stack->currentIndex();
    if (w->objectName().isEmpty() && index >= 0 && index < 6) return QString::fromLatin1(first[index]);
    QWidget* named = w;
    if (auto* scroll = qobject_cast<QScrollArea*>(w); scroll && w->objectName().isEmpty() && scroll->widget()) named = scroll->widget();
    QString n = named->objectName();
    if (n.isEmpty() || n.startsWith(QStringLiteral("qt_"))) n = QString::fromLatin1(named->metaObject()->className());
    if (n.startsWith(u'Q') && n.size() > 1 && n.at(1).isUpper()) n = n.mid(1);
    for (const QString& tail : {QStringLiteral("Panel"), QStringLiteral("panel"), QStringLiteral("Widget")})
        if (n.endsWith(tail) && n.size() > tail.size()) n.chop(tail.size());
    if (!n.isEmpty()) n[0] = n.at(0).toUpper();
    static const QRegularExpression camel(QStringLiteral("([a-z0-9])([A-Z])"));
    n.replace(camel, QStringLiteral("\\1 \\2"));
    if (n == u"Widget" || n == u"Scroll Area" || n == u"Frame") n = QStringLiteral("panel %1").arg(index);  // no name to give
    return n;
}

QJsonArray xyz(const ON_3dPoint& p) { return {p.x, p.y, p.z}; }

}  // namespace

QJsonObject MainWindow::mcpLook() const
{
    QJsonObject o;
    o["selected"] = int(m_doc.selected().size());
    int points = 0;
    for (const auto& [id, list] : m_doc.selectedPoints()) points += int(list.size());
    const int subd = int(m_doc.subdParts().size());
    o["subd_parts"] = subd;
    o["points"] = subd ? 0 : points;  // a SubD's picked parts are told as parts (their control points count as selected too)
    o["parts"] = int(m_doc.faceParts().size() + m_doc.edgeParts().size() + m_doc.meshFaceParts().size());
    ViewportWidget* active = activeViewport();
    o["active"] = active ? active->title() : QString();
    QJsonArray vps;
    for (ViewportWidget* vp : m_viewports) {
        // Card 58F: the layout page's own view (titled Page) is listed only while a page is shown: it looked like a
        // viewport left behind (after describe), and is not one of the model's.
        if (vp == m_pageView && !vp->isVisible()) continue;
        const QJsonObject cam = cameraJson(vp);
        QJsonObject v{{"title", vp->title()},
                      {"shown", vp->isVisible()},
                      {"mode", ViewportWidget::displayModeName(vp->displayMode())},
                      {"perspective", cam.value(QStringLiteral("perspective"))},
                      {"direction", cam.value(QStringLiteral("direction"))}};
        if (cam.value(QStringLiteral("perspective")).toBool()) {
            v["eye"] = cam.value(QStringLiteral("eye"));
            v["target"] = cam.value(QStringLiteral("target"));
            v["distance"] = cam.value(QStringLiteral("distance"));
            v["lens"] = cam.value(QStringLiteral("lens"));
        } else {
            v["centre"] = xyz(vp->viewCentre());
            v["pixels_per_unit"] = vp->pixelsPerUnit();
        }
        vps.append(v);
    }
    o["viewports"] = vps;
    o["panel"] = panelName(m_panels);
    o["panel_shown"] = m_panels && m_panels->isVisible();
    QJsonArray wins;
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (w == this || !w->isVisible() || !controlWindowKind(w)) continue;
        wins.append(QJsonObject{{"title", w->windowTitle()}, {"modal", w->isModal() || w->windowModality() != Qt::NonModal}});
    }
    o["windows"] = wins;
    // Card 77N: the node graph, so a command that edits it (NodeSet) is not answered with "nothing changed": each node's
    // kind and a stamp of what is set on it, and the links.
    if (m_nodeEditor) {
        const dn::nodes::Graph& g = m_nodeEditor->rootGraph();
        QJsonObject nodes;
        for (const dn::nodes::Node& n : g.nodes()) {
            std::string set = std::to_string(n.x) + "," + std::to_string(n.y) + (n.preview ? "p" : "") + (n.bypass ? "b" : "") +
                              (n.collapsed ? "c" : "") + (n.frozen ? "f" : "");
            for (const auto& [port, data] : n.values) {
                set += "\n" + port + "=";
                for (const dn::nodes::Value& v : data) set += dn::nodes::toText(v) + ";";
            }
            for (const auto& [key, value] : n.props) set += "\n" + key + ":" + value;
            for (const std::string& r : n.refs) set += "\n" + r;
            nodes.insert(QString::number(n.id), QJsonArray{QString::fromStdString(n.kind), QString::number(qulonglong(std::hash<std::string>{}(set)), 16)});
        }
        QJsonArray links;
        for (const dn::nodes::Link& l : g.links())
            links.append(QStringLiteral("%1.%2 -> %3.%4").arg(l.from).arg(QString::fromStdString(l.out)).arg(l.to).arg(QString::fromStdString(l.in)));
        o["nodes"] = nodes;
        o["node_links"] = links;
    }
    return o;
}
