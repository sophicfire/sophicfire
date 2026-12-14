// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Nodes card, the node library (docs/commands/nodes.md, 修正 2026-11-18).
#include "NodeLibrary.h"

#include <QApplication>
#include <QHash>
#include <QLineEdit>
#include <QMimeData>
#include <QPainter>
#include <QScrollBar>
#include <QSettings>
#include <QStyledItemDelegate>
#include <QSvgRenderer>
#include <QVBoxLayout>
#include <algorithm>
#include <map>

#include "Language.h"
#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "NodeTreeUi.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/NativePacks.h"  // card 40D
#include "core/nodes/ScriptNode.h"  // batch 22
#include "core/nodes/Subnet.h"      // batch 23

using namespace dn::nodes;

namespace {

enum Role {
    KindRole = Qt::UserRole,  // a node row's kind key
    HeaderRole,               // a header row's group id
    GroupRole,                // a node row's group id
    DescRole,                 // a node row's line on what it does
    SearchRole,               // the words a filter matches
    CountRole,                // a header's number of rows
    SubRole,                  // batch 24 card I: a small heading inside a group (the kinds' NodeKind::group)
};

// The basic nodes' one line each (command nodes show their menu words and ports instead).
QString basicLine(const std::string& key)
{
    static const std::map<std::string, QString> lines = {
        {"number", qtr("A number you type")},
        {"slider", qtr("A number dragged between Min and Max")},
        {"integer", qtr("A whole number")},
        {"boolean", qtr("Yes or no")},
        {"text", qtr("A piece of text")},
        {"point", qtr("A point from X, Y, Z")},
        {"vector", qtr("A direction from X, Y, Z")},
        {"plane", qtr("A plane from an origin and two axes")},
        {"list", qtr("Joins up to six inputs into one list")},
        {"list.item", qtr("One item of a list, by its index")},
        {"list.length", qtr("How many items a list has")},
        {"list.range", qtr("Count numbers spread evenly from Start to End")},
        {"list.series", qtr("Count numbers from Start, Step apart")},
        {"expression", qtr("Works out a formula of x, y, z, a, b")},
        {"model.pick", qtr("Objects taken from the model")},
    };
    const auto it = lines.find(key);
    if (it == lines.end() && key == kJsScriptKind) return qtr("JavaScript with inputs and outputs of your own; reads geometry with dn");  // card 38A
    if (it == lines.end() && (key == kScriptKind || key.rfind("user:", 0) == 0 || key.rfind("native:", 0) == 0))  // batch 22; 40D
        return key == kScriptKind ? qtr("Python code with inputs and outputs of your own") : QString::fromStdString(userKindDescription(key));
    if (it != lines.end()) return it->second;
    // Batch 22's kinds carry their own sentence (core/nodes/KindsWords.cpp); the tree kinds theirs (card C).
    const std::string d = kindDescription(key);
    return d.empty() ? treeKindLine(key) : qtr(QString::fromStdString(d));
}

// The English word of a command group (the registry's category), which the registry's names translate.
QString groupWord(const std::string& g)
{
    static const std::map<std::string, const char*> words = {
        {"curve", "Curve"},       {"surface", "Surface"}, {"solid", "Solid"},       {"subd", "SubD"},     {"mesh", "Mesh"},
        {"transform", "Transform"}, {"analyze", "Analyze"}, {"drafting", "Drafting"}, {"sketch", "Sketch"}, {"edit", "Edit"},
        {"view", "View"},         {"display", "Display"}, {"select", "Select"},     {"tools", "Tools"},   {"window", "Window"},
        {"file", "File"},         {"help", "Help"},       {"render", "Render"},     {"terrain", "Terrain"}, {"jewelry", "Jewelry"},
        {"voxel", "Voxel"},       {"sculpt", "Sculpt"},   {"cplane", "CPlane"},
    };
    const auto it = words.find(g);
    if (it != words.end()) return QString::fromLatin1(it->second);
    QString s = QString::fromStdString(g);
    if (!s.isEmpty()) s[0] = s[0].toUpper();
    return s;
}

int groupOrder(const std::string& g)
{
    static const std::vector<std::string> order = {"curve", "surface", "solid", "subd", "mesh", "transform", "analyze", "drafting",
                                                   "sketch", "edit", "select", "view", "display", "tools"};
    const auto it = std::find(order.begin(), order.end(), g);
    return it != order.end() ? int(it - order.begin()) : int(order.size());
}

QIcon dotIcon(const QColor& c);

// Card 40D: a native pack's kind shows its own SVG icon (NodePlugin.h), else the usual dot.
QIcon nativeIcon(const NodeKind& k)
{
    const QByteArray svg = QByteArray::fromStdString(nativeKindIcon(k.key));
    QSvgRenderer r(svg);
    if (svg.isEmpty() || !r.isValid()) return dotIcon(nodeBandColour(k));
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    r.render(&p, QRectF(2, 2, 28, 28));
    return QIcon(pm);
}

QIcon dotIcon(const QColor& c)
{
    QPixmap pm(32, 32);
    pm.setDevicePixelRatio(2);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(c.darker(130));
    p.setBrush(c);
    p.drawRoundedRect(QRectF(2.5, 2.5, 11, 11), 3, 3);
    return QIcon(pm);
}

// Rows: a header in bold with its fold arrow; a node with its icon, name and a grey line below.
class RowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QSize s = QStyledItemDelegate::sizeHint(o, i);
        const bool header = i.data(HeaderRole).isValid();
        if (i.data(SubRole).isValid()) return {s.width(), 20};
        return {s.width(), header ? 26 : 38};
    }
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& i) const override
    {
        p->save();
        const QRect r = opt.rect;
        const QPalette& pal = opt.palette;
        if (i.data(HeaderRole).isValid()) {
            QColor bg = pal.color(QPalette::Window);
            bg = bg.lightness() < 128 ? bg.lighter(125) : bg.darker(106);
            p->fillRect(r, bg);
            QFont f = opt.font;
            f.setBold(true);
            p->setFont(f);
            p->setPen(pal.color(QPalette::WindowText));
            p->drawText(r.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, i.data(Qt::DisplayRole).toString());
            p->restore();
            return;
        }
        if (i.data(SubRole).isValid()) {  // a small grey heading, indented under its group's header
            QFont f = opt.font;
            f.setPointSizeF(opt.font.pointSizeF() * 0.85);
            f.setBold(true);
            p->setFont(f);
            QColor grey = pal.color(QPalette::Text);
            grey.setAlphaF(0.55);
            p->setPen(grey);
            p->drawText(r.adjusted(14, 0, -8, 0), Qt::AlignBottom | Qt::AlignLeft, i.data(Qt::DisplayRole).toString());
            p->restore();
            return;
        }
        if (opt.state & QStyle::State_Selected) p->fillRect(r, pal.color(QPalette::Highlight));
        else if (opt.state & QStyle::State_MouseOver) p->fillRect(r, pal.color(QPalette::Highlight).lighter(170));
        const QColor text = (opt.state & QStyle::State_Selected) ? pal.color(QPalette::HighlightedText) : pal.color(QPalette::Text);
        const QIcon icon = i.data(Qt::DecorationRole).value<QIcon>();
        icon.paint(p, QRect(r.left() + 14, r.top() + (r.height() - 22) / 2, 22, 22));
        const int x = r.left() + 44;
        const int w = r.right() - x - 6;
        p->setPen(text);
        p->setFont(opt.font);
        const QFontMetrics fm(opt.font);
        p->drawText(QRect(x, r.top() + 3, w, fm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                    fm.elidedText(i.data(Qt::DisplayRole).toString(), Qt::ElideRight, w));
        QFont small = opt.font;
        small.setPointSizeF(opt.font.pointSizeF() * 0.85);
        p->setFont(small);
        QColor grey = text;
        grey.setAlphaF(0.6);
        p->setPen(grey);
        const QFontMetrics sm(small);
        p->drawText(QRect(x, r.top() + 3 + fm.height(), w, sm.height() + 2), Qt::AlignLeft | Qt::AlignVCenter,
                    sm.elidedText(i.data(DescRole).toString(), Qt::ElideRight, w));
        p->restore();
    }
};

const QStringList kDefaultFrequent = {QStringLiteral("slider"),          QStringLiteral("number"),
                                      QStringLiteral("point"),           QStringLiteral("cmd:curve.circle"),
                                      QStringLiteral("cmd:curve.line"),  QStringLiteral("cmd:surface.extrude_crv"),
                                      QStringLiteral("list.range"),      QStringLiteral("expression")};
constexpr int kFrequentRows = 10;

}  // namespace

// ---------------------------------------------------------------- list

QString NodeLibraryList::mimeType() { return QStringLiteral("application/x-dnurbs-node-kind"); }

QStringList NodeLibraryList::mimeTypes() const { return {mimeType()}; }

QMimeData* NodeLibraryList::mimeData(const QList<QListWidgetItem*>& items) const
{
    for (QListWidgetItem* it : items)
        if (const QString key = it->data(KindRole).toString(); !key.isEmpty()) {
            auto* m = new QMimeData;
            m->setData(mimeType(), key.toUtf8());
            m->setText(it->text());
            return m;
        }
    return nullptr;
}

// ---------------------------------------------------------------- panel

NodeLibrary::NodeLibrary(NodeEditorWindow* editor) : QWidget(editor), m_editor(editor)
{
    setObjectName(QStringLiteral("nodeLibrary"));
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->setSpacing(4);
    m_filter = new QLineEdit(this);
    m_filter->setObjectName(QStringLiteral("nodeLibraryFilter"));
    m_filter->setPlaceholderText(qtr("Filter nodes (English or Chinese)"));
    m_filter->setClearButtonEnabled(true);
    lay->addWidget(m_filter);
    m_list = new NodeLibraryList(this);
    m_list->setObjectName(QStringLiteral("nodeLibraryList"));
    m_list->setItemDelegate(new RowDelegate(m_list));
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setDragEnabled(true);
    m_list->setDragDropMode(QAbstractItemView::DragOnly);
    m_list->setMouseTracking(true);
    m_list->setUniformItemSizes(false);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    lay->addWidget(m_list, 1);

    QSettings s;
    m_open = s.contains(QStringLiteral("nodeEditor/libraryOpen"))
                 ? s.value(QStringLiteral("nodeEditor/libraryOpen")).toStringList()
                 : QStringList{QStringLiteral("frequent"), QStringLiteral("Params"), QStringLiteral("Vector"), QStringLiteral("List"),
                               QStringLiteral("Tree"), QStringLiteral("Math"), QStringLiteral("Model")};

    connect(m_filter, &QLineEdit::textChanged, this, [this] { applyFilter(); });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
        if (it->data(HeaderRole).isValid()) toggle(it);
    });
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
        const QString key = it->data(KindRole).toString();
        if (!key.isEmpty()) m_editor->placeNode(key.toStdString(), nullptr);
    });
    rebuild();
}

void NodeLibrary::setFilter(const QString& text) { m_filter->setText(text); }

void NodeLibrary::noteUsed(const std::string& kind)
{
    QSettings s;
    QVariantMap uses = s.value(QStringLiteral("nodeEditor/uses")).toMap();
    const QString k = QString::fromStdString(kind);
    uses[k] = uses.value(k).toInt() + 1;
    s.setValue(QStringLiteral("nodeEditor/uses"), uses);
    // Later: this runs inside the list's own double-click (or a drop), and rebuilding deletes the row being clicked.
    QMetaObject::invokeMethod(this, [this] { rebuild(); }, Qt::QueuedConnection);
}

void NodeLibrary::rebuild()
{
    const int scroll = m_list->verticalScrollBar()->value();
    m_list->clear();
    // Built once: the command icons are the slow part.
    static QHash<QString, QIcon> icons;

    auto addHeader = [this](const QString& id, const QString& title, int count) {
        auto* h = new QListWidgetItem(m_list);
        h->setData(HeaderRole, id);
        h->setData(CountRole, count);
        h->setData(Qt::UserRole + 20, title);
        h->setFlags(Qt::ItemIsEnabled);
        return h;
    };
    auto addRow = [this](const NodeKind& k, const QString& group) {
        auto* it = new QListWidgetItem(m_list);
        const QString key = QString::fromStdString(k.key);
        const QString title = m_editor->kindTitle(k);
        QString other;
        QString desc;
        if (k.category == "Command") {
            const std::string id = k.key.substr(4);
            QString label = m_editor->commandLabel(id);
            other = NodeEditorWindow::chineseOf(label);
            if (other.isEmpty()) other = NodeEditorWindow::chineseOf(title);
            // Where it is in the menus, in the interface's language ("Surface › Extrude Curve › Straight"), else its
            // menu words.
            const QStringList english = m_editor->commandMenuPath(id);
            QStringList path;
            for (const QString& m : english)
                if (!m.isEmpty()) path << qtr(m);
            if (!path.isEmpty()) desc = path.join(QStringLiteral(" › "));
            else if (!label.isEmpty() && label != title) desc = qtr(label);
            // An item inside a submenu says little alone ("Straight" under Extrude Curve): the submenu's name with it.
            if (english.size() >= 3) {
                const QString sub = NodeEditorWindow::chineseOf(english[english.size() - 2]);
                const QString item = NodeEditorWindow::chineseOf(english.back());
                if (!sub.isEmpty() && !item.isEmpty()) other = QStringLiteral("%1 · %2").arg(sub, item);
            }
            if (!icons.contains(key)) icons.insert(key, m_editor->commandIcon(id));
            it->setIcon(icons.value(key));
        } else {
            other = NodeEditorWindow::chineseOf(QString::fromStdString(k.name), true);
            if (other == title) other = QString::fromStdString(k.name);  // the interface is Chinese: the English beside it
            desc = basicLine(k.key);
            // Batch 23: a saved subnet node says its category and version before its description.
            if (const auto a = assetOf(k.key)) {
                QString head = a->category.empty() ? QString() : QString::fromStdString(a->category) + QStringLiteral(" · ");
                head += qtr("version %1", a->version);
                desc = desc.isEmpty() ? head : head + QStringLiteral(" · ") + desc;
            }
            if (!icons.contains(key)) icons.insert(key, k.key.rfind("native:", 0) == 0 ? nativeIcon(k) : dotIcon(nodeBandColour(k)));  // card 40D
            it->setIcon(icons.value(key));
        }
        QStringList ins, outs;
        for (const Port& p : k.inputs) ins << NodeEditorWindow::portWord(k, p.name);
        for (const Port& p : k.outputs) outs << NodeEditorWindow::portWord(k, p.name);
        const QString ports = QStringLiteral("%1 → %2").arg(ins.isEmpty() ? QStringLiteral("—") : ins.join(QStringLiteral(", ")),
                                                            outs.join(QStringLiteral(", ")));
        const QString shown = other.isEmpty() || other == title ? title : QStringLiteral("%1  %2").arg(title, other);
        it->setText(shown);
        it->setData(KindRole, key);
        it->setData(GroupRole, group);
        it->setData(DescRole, desc.isEmpty() ? ports : QStringLiteral("%1 · %2").arg(desc, ports));
        it->setData(SearchRole, m_editor->kindSearchText(k) + u' ' + desc);
        // The tooltip: every port with what it takes.
        QStringList tip{QStringLiteral("<b>%1</b>").arg(shown.toHtmlEscaped())};
        if (!desc.isEmpty()) tip << desc.toHtmlEscaped();
        auto portLines = [&k](const std::vector<Port>& ps) {
            QStringList l;
            for (const Port& p : ps)
                l << QStringLiteral("%1 (%2)").arg(NodeEditorWindow::portWord(k, p.name), NodeEditorWindow::nodeWord(typeName(p.type)));
            return l.join(QStringLiteral(", ")).toHtmlEscaped();
        };
        if (!k.inputs.empty()) tip << qtr("Inputs: %1", portLines(k.inputs));
        tip << qtr("Outputs: %1", portLines(k.outputs));
        tip << QStringLiteral("<i>%1</i>").arg(qtr("Drag onto the canvas, or double-click to add").toHtmlEscaped());
        it->setToolTip(tip.join(QStringLiteral("<br>")));
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
        return it;
    };

    // Frequent: the kinds added most, then a few to start with.
    {
        const QVariantMap uses = QSettings().value(QStringLiteral("nodeEditor/uses")).toMap();
        std::vector<std::pair<int, QString>> used;
        for (auto it = uses.begin(); it != uses.end(); ++it) used.push_back({it.value().toInt(), it.key()});
        std::stable_sort(used.begin(), used.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        QStringList keys;
        for (const auto& u : used) keys << u.second;
        for (const QString& d : kDefaultFrequent) keys << d;
        std::vector<const NodeKind*> rows;
        for (const QString& key : keys) {
            if (int(rows.size()) >= kFrequentRows) break;
            const NodeKind* k = findKind(key.toStdString());
            if (k && std::find(rows.begin(), rows.end(), k) == rows.end()) rows.push_back(k);
        }
        addHeader(QStringLiteral("frequent"), qtr("Frequent"), int(rows.size()));
        for (const NodeKind* k : rows) addRow(*k, QStringLiteral("frequent"));
    }
    // The basic nodes by category, then the commands by their menu.
    for (const std::string& cat : basicCategories()) {
        std::vector<const NodeKind*> rows;
        for (const NodeKind& k : nodeKinds())
            if (k.category == cat && !kindPrivate(k.key)) rows.push_back(&k);  // batch 23: not each subnet's own kind
        if (rows.empty()) continue;
        addHeader(QString::fromStdString(cat), NodeEditorWindow::nodeWord(cat), int(rows.size()));
        // Batch 24 card I: kinds with sub-groups (the curve nodes) listed group by group under small headings, the
        // groups in the order their first kind comes (kinds without one first).
        std::vector<std::string> subs;
        for (const NodeKind* k : rows)
            if (std::find(subs.begin(), subs.end(), k->group) == subs.end()) subs.push_back(k->group);
        if (subs.size() > 1 || (subs.size() == 1 && !subs.front().empty())) {
            std::stable_sort(subs.begin(), subs.end(), [](const std::string& a, const std::string& b) { return a.empty() && !b.empty(); });
            std::stable_sort(rows.begin(), rows.end(), [&](const NodeKind* a, const NodeKind* b) {
                return std::find(subs.begin(), subs.end(), a->group) < std::find(subs.begin(), subs.end(), b->group);
            });
        }
        std::string sub;
        for (const NodeKind* k : rows) {
            if (!k->group.empty() && k->group != sub) {
                auto* h = new QListWidgetItem(m_list);
                h->setText(NodeEditorWindow::nodeWord(k->group));
                h->setData(SubRole, QString::fromStdString(k->group));
                h->setData(GroupRole, QString::fromStdString(cat));
                h->setFlags(Qt::ItemIsEnabled);
            }
            sub = k->group;
            addRow(*k, QString::fromStdString(cat));
        }
    }
    std::map<std::pair<int, std::string>, std::vector<const NodeKind*>> groups;
    for (const NodeKind& k : nodeKinds())
        if (k.category == "Command") groups[{groupOrder(k.group), k.group}].push_back(&k);
    for (auto& [g, rows] : groups) {
        std::sort(rows.begin(), rows.end(), [](const NodeKind* a, const NodeKind* b) { return a->name < b->name; });
        const QString id = QStringLiteral("cmd:") + QString::fromStdString(g.second);
        addHeader(id, qtr("Commands: %1", qtr(groupWord(g.second))), int(rows.size()));
        for (const NodeKind* k : rows) addRow(*k, id);
    }

    // Batch 22 (docs/commands/nodes.md, 第二步): the Python script node, then the node packs' kinds (My Nodes first).
    if (const NodeKind* script = findKind(kScriptKind)) {
        const NodeKind* js = findKind(kJsScriptKind);  // card 38A
        addHeader(QStringLiteral("Script"), NodeEditorWindow::nodeWord("Script"), js ? 2 : 1);
        addRow(*script, QStringLiteral("Script"));
        if (js) addRow(*js, QStringLiteral("Script"));
    }
    for (const NodePack& pack : nodePacks()) {
        if (!pack.enabled || pack.kinds.empty()) continue;
        const QString id = QStringLiteral("pack:") + QString::fromStdString(pack.name);
        addHeader(id, pack.name == kMyNodesPack ? qtr("My Nodes") : qtr("Pack: %1", QString::fromStdString(pack.name)), int(pack.kinds.size()));
        for (const std::string& key : pack.kinds)
            if (const NodeKind* k = findKind(key)) addRow(*k, id);
    }
    applyFilter();
    m_list->verticalScrollBar()->setValue(scroll);
}

void NodeLibrary::applyFilter()
{
    const QString t = m_filter->text().trimmed();
    QHash<QString, int> shownIn;
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem* it = m_list->item(i);
        if (it->data(HeaderRole).isValid()) continue;
        const QString group = it->data(GroupRole).toString();
        if (it->data(SubRole).isValid()) {  // small headings only while the list is not filtered
            it->setHidden(!t.isEmpty() || !m_open.contains(group));
            continue;
        }
        bool show;
        if (t.isEmpty()) show = m_open.contains(group);
        else show = group != u"frequent" && it->data(SearchRole).toString().contains(t, Qt::CaseInsensitive);
        it->setHidden(!show);
        if (show) ++shownIn[group];
    }
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem* it = m_list->item(i);
        if (!it->data(HeaderRole).isValid()) continue;
        const QString id = it->data(HeaderRole).toString();
        const bool open = t.isEmpty() ? m_open.contains(id) : true;
        const int count = t.isEmpty() ? it->data(CountRole).toInt() : shownIn.value(id);
        it->setHidden(!t.isEmpty() && count == 0);
        it->setText(QStringLiteral("%1  %2  (%3)").arg(open ? QStringLiteral("▾") : QStringLiteral("▸"),
                                                        it->data(Qt::UserRole + 20).toString()).arg(count));
    }
}

void NodeLibrary::toggle(QListWidgetItem* header)
{
    if (!m_filter->text().trimmed().isEmpty()) return;  // a filter shows every group with matches open
    const QString id = header->data(HeaderRole).toString();
    if (m_open.contains(id)) m_open.removeAll(id);
    else m_open << id;
    saveOpenGroups();
    applyFilter();
}

void NodeLibrary::saveOpenGroups() const { QSettings().setValue(QStringLiteral("nodeEditor/libraryOpen"), m_open); }

QStringList NodeLibrary::visibleRows() const
{
    QStringList out;
    for (int i = 0; i < m_list->count(); ++i)
        if (!m_list->item(i)->isHidden() && !m_list->item(i)->data(SubRole).isValid()) out << m_list->item(i)->text();
    return out;
}
