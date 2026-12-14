// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 22, node player card (docs/commands/nodes.md, 第二步): a node kind's help (F1 or right-click > Help on a node),
// and NodePluginList (the node kinds by source; node packs turned on and off, added, reloaded). Our own words.
#include "NodeExtras.h"

#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <map>

#include "Language.h"
#include "NodeEditor.h"
#include "NodeLibrary.h"
#include "NodeTreeUi.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/NodeKinds.h"

#include "core/nodes/NativePacks.h"  // card 40D
#include "core/nodes/ScriptNode.h"

using namespace dn::nodes;

namespace {

// What each basic kind does, a little longer than the library's line.
const std::map<std::string, const char*>& basicHelp()
{
    static const std::map<std::string, const char*> h = {
        // Batch 23: subnets (docs/commands/nodes.md, 子网).
        {"subnet", QT_TRANSLATE_NOOP("DNURBS", "A graph packed into one node: select nodes and press Cmd+Shift+G. Double-click it (or press I) to go inside, U to come back; its inputs and outputs are the Subnet Input and Output nodes inside. Save it as a node of My Nodes to use it again.")},
        {"subnet.in", QT_TRANSLATE_NOOP("DNURBS", "Inside a subnet: one of its inputs. What comes into the subnet's input of this name comes out here; its name and type are set in the side panel.")},
        {"subnet.out", QT_TRANSLATE_NOOP("DNURBS", "Inside a subnet: one of its outputs. What comes in here goes out of the subnet's output of this name.")},
        {"number", QT_TRANSLATE_NOOP("DNURBS", "A number typed on the node or in the side panel. Click the arrow at either end of the field to step it (by a tenth of its size: 0.1 for 1 to 9, 1 for 10 to 99; Shift for smaller steps; hold the arrow to keep stepping), click the middle to type, or drag the field left or right. In the side panel, Type Integer makes it give whole numbers, and Decimal places rounds it. Several numbers separated by ';' make a list.")},
        {"slider", QT_TRANSLATE_NOOP("DNURBS", "A number dragged on the node between Min and Max (a typed value outside them is kept inside, with a warning). NodePlayer asks for it by default.")},
        {"integer", QT_TRANSLATE_NOOP("DNURBS", "A whole number.")},
        {"boolean", QT_TRANSLATE_NOOP("DNURBS", "A switch: yes or no. Click the box in the side panel.")},
        {"text", QT_TRANSLATE_NOOP("DNURBS", "A piece of text, passed on as it is.")},
        {"point", QT_TRANSLATE_NOOP("DNURBS", "A point made from X, Y and Z.")},
        {"vector", QT_TRANSLATE_NOOP("DNURBS", "A direction made from X, Y and Z.")},
        {"plane", QT_TRANSLATE_NOOP("DNURBS", "A plane through Origin, along X Axis and Y Axis (they must not be parallel).")},
        {"list", QT_TRANSLATE_NOOP("DNURBS", "Joins inputs A to F, in that order, into one list; inputs left empty are skipped.")},
        // Batch 28 card D: the joining nodes, each saying how it differs from the others.
        {"tree.merge", QT_TRANSLATE_NOOP("DNURBS", "Joins trees branch by branch: branches with the same path become one branch (A's items first). Two plain lists (each one branch, {0}) give one branch, the same as List; trees with branches {0} and {1} keep them apart.")},
        {"tree.entwine", QT_TRANSLATE_NOOP("DNURBS", "Puts each input in a branch of its own: A in {0}, B in {1} … (inputs left empty are skipped). Two lists of 11 points give 2 branches of 11, so a node after it runs once per branch.")},
        {"list.weave", QT_TRANSLATE_NOOP("DNURBS", "Weaves up to four lists into one list, taking items in turn as Pattern says (0 for A … 3 for D): pattern 0;1 with A = a1, a2 and B = b1, b2 gives a1, b1, a2, b2.")},
        {"list.item", QT_TRANSLATE_NOOP("DNURBS", "One item of a list by its index; past the end it wraps round to the start, and a negative index counts from the end.")},
        {"list.length", QT_TRANSLATE_NOOP("DNURBS", "How many items the list has.")},
        {"list.range", QT_TRANSLATE_NOOP("DNURBS", "Count numbers spread evenly from Start to End, both ends included.")},
        {"list.series", QT_TRANSLATE_NOOP("DNURBS", "Count numbers starting at Start, Step apart.")},
        {"expression", QT_TRANSLATE_NOOP("DNURBS", "Works out the formula in Expression with x, y, z, a and b: + - * / % ^, comparisons, and, or, not, if(c, a, b), sin cos tan sqrt abs min max pow floor ceil round log exp rad deg, pi and e. Angles are in radians.")},
        {"model.pick", QT_TRANSLATE_NOOP("DNURBS", "Objects of the model in the graph. Select them in a viewport and press R on the canvas (Reference Selected): a node holding them is added at the mouse. On a node: right-click for Use Selected (replace), Add Selected, Remove Selected, Select in Model and Remove Deleted, or type a name or layer pattern in the panel on the right to take every object that matches (also ones added later). When they change in the model, the node and everything after it compute again; the node says how many were deleted. NodePlayer asks for them by default.")},
        {"script.js", QT_TRANSLATE_NOOP("DNURBS", "Runs JavaScript in Sophicfire itself, sandboxed: no Python, no files, no network, and no Full permission needed. Each input is a variable: numbers, text, true/false, points and vectors as [x, y, z], planes as {origin, x, y, z}, geometry as {id, kind} that dn reads (dn.surfaceAt(s, u, v), dn.closestPoint(s, p), dn.isocurve(s, 'u', t), dn.pointAtLength(c, d), dn.curveLength(c) ...); an empty input is null. The outputs are declared already: assign them (a list gives several values; a dn result gives its geometry). What print() writes comes out of Log.")},
        {"loop", QT_TRANSLATE_NOOP("DNURBS", "Computes the graph inside again and again: double-click it to go inside. A Subnet Input and a Subnet Output of the same name carry a state from one iteration to the next (the first gets the Loop's input); an output of its own collects every iteration's result, a branch {i} each. Loop Index gives the iteration's number, Loop Stop ends it (Stop true; Keep: count that last iteration). Max Iterations caps it; Iterations says how many ran. Loops can sit inside loops.")},
        {"foreach", QT_TRANSLATE_NOOP("DNURBS", "Computes the graph inside once for each piece of Pieces: double-click it to go inside. By says what a piece is: item (each value), branch (each list), connected (each connected piece of a mesh, SubD or polysurface), group (each point or face group of a geometry, the part in the group) or count (Pieces is a number N: N times). Inside, Piece gives the piece, its index, how many there are and the group's name; Subnet Inputs are the same for every piece. Each output gathers every piece's result, a branch {i} each; Count says how many pieces ran. An error says which piece and which node. Right-click: Show Iteration keeps one piece's inside to look at.")},
        {"branch", QT_TRANSLATE_NOOP("DNURBS", "Computes only one side of the graph inside: double-click it to go inside. Each Choose inside passes on If True when Condition is true, else If False; only the Subnet Outputs and what they need through the side passed on are computed, and the nodes of the other side are not run (a note on each says so). Nodes both sides use run once.")},
        {"script", QT_TRANSLATE_NOOP("DNURBS", "Runs Python code (the computer's own python3). Add, rename and type its inputs and outputs in the side panel; each input is a Python variable (numbers, text, True/False, points and vectors as Point and Vector with .x .y .z, planes as Plane, geometry as a Geometry that dn reads: dn.surface_at(s, u, v), dn.closest_point(s, p), dn.isocurve(s, \"u\", t), dn.point_at_length(c, l), dn.curve_length(c) ..., each also taking a list in one call; dn also makes and changes geometry with every function of run_code's dn in snake_case: dn.circle((0, 0, 0), 5), dn.loft([a, b]), dn.move(g, (0, 0, 5)) ...; typing dn. in the code lists them), and each output is read back by name after the code has run (a list gives several values, a tuple of two or three numbers is a point). What the code prints comes out of Log; an error is shown on the node with its line. Save as Node Kind keeps it as a node of its own under My Nodes.")},
    };
    return h;
}

// The library's group of the script node (shown through NodeEditorWindow::nodeWord).
[[maybe_unused]] const char* kScriptWord = QT_TRANSLATE_NOOP("DNURBS", "Script");

QString typeWord(Type t) { return NodeEditorWindow::nodeWord(typeName(t)); }

QString portsTable(const NodeKind& k, const std::vector<Port>& ports, bool inputs)
{
    if (ports.empty()) return QStringLiteral("<p>%1</p>").arg(qtr("None."));
    QString h = QStringLiteral("<table cellspacing='0' cellpadding='3' border='0' width='100%'>");
    h += QStringLiteral("<tr style='background:#e8ebef'><th align='left'>%1</th><th align='left'>%2</th>").arg(qtr("Name"), qtr("Type"));
    if (inputs) h += QStringLiteral("<th align='left'>%1</th><th align='left'>%2</th>").arg(qtr("Default"), qtr("Notes"));
    h += QStringLiteral("</tr>");
    for (const Port& p : ports) {
        h += QStringLiteral("<tr><td><b>%1</b></td><td>%2</td>").arg(NodeEditorWindow::portWord(k, p.name).toHtmlEscaped(), typeWord(p.type).toHtmlEscaped());
        if (inputs) {
            QStringList d;
            for (const Value& v : p.defaults) d << QString::fromStdString(toText(v));
            QStringList notes;
            if (p.wholeList) notes << qtr("takes the whole list at once");
            if (p.optional) notes << qtr("may be left empty");
            if (p.multiline) notes << qtr("several lines");
            h += QStringLiteral("<td>%1</td><td>%2</td>").arg(d.join(QStringLiteral("; ")).toHtmlEscaped(), notes.join(QStringLiteral(", ")).toHtmlEscaped());
        }
        h += QStringLiteral("</tr>");
    }
    return h + QStringLiteral("</table>");
}

QPointer<QDialog>& helpWindow()
{
    static QPointer<QDialog> w;
    return w;
}

QString categoryWord(const NodeKind& k)
{
    if (k.category == "User") return qtr("My Nodes");
    return NodeEditorWindow::nodeWord(k.category);
}

}  // namespace

QString nodeKindLine(const std::string& kind)
{
    const auto it = basicHelp().find(kind);
    if (it != basicHelp().end()) return qtr(it->second);
    if (kind.rfind("subnet:", 0) == 0) return qtr(basicHelp().at("subnet"));  // batch 23
    if (kind.rfind("loop:", 0) == 0) return qtr(basicHelp().at("loop"));  // card 38A
    if (kind.rfind("foreach:", 0) == 0) return qtr(basicHelp().at("foreach"));  // card 43C
    if (kind.rfind("branch:", 0) == 0) return qtr(basicHelp().at("branch"));
    if (kind == kJsScriptKind || kind.rfind("script.js:", 0) == 0) return qtr(basicHelp().at("script.js"));  // card 38A
    if (kind == kScriptKind || kindPrivate(kind)) return qtr(basicHelp().at("script"));
    const std::string d = userKindDescription(kind);
    if (!d.empty()) return QString::fromStdString(d);
    // Batch 28 card D: the other kinds' own sentence (the node library's line), rather than "No description."
    if (const std::string w = kindDescription(kind); !w.empty()) return qtr(QString::fromStdString(w));
    return treeKindLine(kind);
}

namespace {
// Batch 28 card D: List, Merge, Entwine and Weave all join inputs; their help says how each does it.
bool joinsInputs(const std::string& key) { return key == "list" || key == "tree.merge" || key == "tree.entwine" || key == "list.weave"; }
}  // namespace

QString nodeKindHelpHtml(const NodeEditorWindow* editor, const std::string& key)
{
    const NodeKind* k = findKind(key);
    if (!k) return QStringLiteral("<h2>%1</h2><p>%2</p>").arg(QString::fromStdString(key).toHtmlEscaped(),
                                                             qtr("This kind of node is not known to this Sophicfire (a newer one, or a node pack that is not here).").toHtmlEscaped());
    const QString title = editor ? editor->kindTitle(*k) : QString::fromStdString(k->name);
    QString h = QStringLiteral("<h2>%1</h2>").arg(title.toHtmlEscaped());
    if (k->category == "Command") {
        const std::string id = key.substr(4);
        QStringList path;
        if (editor)
            for (const QString& m : editor->commandMenuPath(id))
                if (!m.isEmpty()) path << qtr(m);
        h += QStringLiteral("<p style='color:#667'>%1</p>").arg(qtr("Command node · %1", QString::fromStdString(id)).toHtmlEscaped());
        h += QStringLiteral("<p>%1</p>").arg(qtr("Runs the command %1 on its own scratch copy of the model's units and tolerance, with this node's inputs as its answers; what the command makes comes out of Result. The model is not changed until you Bake.", QString::fromStdString(k->command)).toHtmlEscaped());
        if (!path.isEmpty()) h += QStringLiteral("<p>%1</p>").arg(qtr("In the menus: %1", path.join(QStringLiteral(" › "))).toHtmlEscaped());
        if (k->input("Steps"))
            h += QStringLiteral("<p>%1</p>").arg(qtr("Geometry is selected before the command starts. Options takes one Name=Value per line. Steps takes the answers one per line, as typed on the command line: {A} to {D} put in those inputs, an empty line is Enter.").toHtmlEscaped());
        h += QStringLiteral("<p><a href='cmd:%1'>%2</a></p>").arg(QString::fromStdString(k->command).toHtmlEscaped(), qtr("The command's own help").toHtmlEscaped());
    } else {
        h += QStringLiteral("<p style='color:#667'>%1</p>").arg(categoryWord(*k).toHtmlEscaped());
        const QString line = nodeKindLine(key);
        h += QStringLiteral("<p>%1</p>").arg((line.isEmpty() ? qtr("No description.") : line).toHtmlEscaped());
        if (k->category == "User") h += QStringLiteral("<p style='color:#667'>%1</p>").arg(qtr("From the node pack %1.", QString::fromStdString(k->group)).toHtmlEscaped());
        if (key.rfind("native:", 0) == 0) {  // card 40D: a native pack's own help, and where it comes from
            if (const std::string more = nativeKindHelp(key); !more.empty()) h += QStringLiteral("<p>%1</p>").arg(QString::fromStdString(more).toHtmlEscaped());
            h += QStringLiteral("<p style='color:#667'>%1</p>").arg(qtr("From the native node pack %1.", QString::fromStdString(k->group)).toHtmlEscaped());
        }
        if (joinsInputs(key))
            h += QStringLiteral("<h3>%1</h3><ul><li>%2</li><li>%3</li><li>%4</li><li>%5</li></ul>")
                     .arg(qtr("Joining inputs: which node").toHtmlEscaped(),
                          qtr("List: all inputs into one list (one branch).").toHtmlEscaped(),
                          qtr("Merge: branches with the same path join; two plain lists give one branch, like List.").toHtmlEscaped(),
                          qtr("Entwine: each input in a branch of its own ({0}, {1} …).").toHtmlEscaped(),
                          qtr("Weave: one list, items taken from the inputs in turn by a pattern.").toHtmlEscaped());
    }

    h += QStringLiteral("<h3>%1</h3>").arg(qtr("Inputs")) + portsTable(*k, k->inputs, true);
    h += QStringLiteral("<h3>%1</h3>").arg(qtr("Outputs")) + portsTable(*k, k->outputs, false);
    h += QStringLiteral("<p>%1</p>").arg(qtr("A value of another type is changed when it can be: numbers, whole numbers, switches and text into each other, points and vectors into each other, text \"x,y,z\" into a point. Inputs of different lengths: the longest list decides how many times the node runs; shorter lists repeat their last value.").toHtmlEscaped());
    // Batch 30D: the pairing that multiplies (the third AI self-test made 125 boxes from 5 branches and 25 numbers).
    h += QStringLiteral("<p>%1</p>").arg(qtr("Trees: inputs are matched branch by branch first, then item by item. A tree of several branches against one plain list uses the whole list again in every branch: 5 branches against 25 numbers runs 5 × 25 = 125 times (the node warns). To pair them one to one, Flatten the tree's input; for each item against all, Graft one input and leave the other a plain list. Set modifiers before connecting.").toHtmlEscaped());
    h += QStringLiteral("<p>%1</p>").arg(qtr("Each run's list gets a branch of its own: a node that gives a list on each run (Divide Curve, Explode, Control Points) and runs several times in a branch puts each run's list in a branch {path;run}, so 6 curves divided give 6 branches. A run that cannot compute leaves an empty item, so later lists stay in step.").toHtmlEscaped());
    h += QStringLiteral("<p><a href='editor:help'>%1</a></p>").arg(qtr("Node editor help").toHtmlEscaped());
    return h;
}

void showNodeKindHelp(NodeEditorWindow* editor, const std::string& kind)
{
    QPointer<QDialog>& w = helpWindow();
    if (!w) {
        w = new QDialog(editor, Qt::Tool);
        w->setObjectName(QStringLiteral("nodeHelpWindow"));
        w->setAttribute(Qt::WA_DeleteOnClose);
        w->resize(460, 520);
        auto* v = new QVBoxLayout(w);
        auto* view = new QTextBrowser(w);
        view->setObjectName(QStringLiteral("nodeHelpText"));
        view->setOpenLinks(false);
        QObject::connect(view, &QTextBrowser::anchorClicked, w, [](const QUrl& u) {
            const QString s = u.toString();
            if (s.startsWith(QStringLiteral("cmd:"))) runNodeWindowCommand(QStringLiteral("CommandHelp ") + s.mid(4));
            else if (s == u"editor:help") runNodeWindowCommand(QStringLiteral("NodeEditorHelp"));
        });
        v->addWidget(view);
    }
    w->setWindowTitle(qtr("Node Help"));
    if (auto* view = w->findChild<QTextBrowser*>(QStringLiteral("nodeHelpText"))) view->setHtml(nodeKindHelpHtml(editor, kind));
    w->show();
    w->raise();
}

// ---------------------------------------------------------------- NodePluginList

namespace {
std::function<void()>& pluginManagerOpener()
{
    static std::function<void()> f;
    return f;
}
}  // namespace

void setPluginManagerOpener(std::function<void()> open) { pluginManagerOpener() = std::move(open); }

QStringList nodeSourcesSummary()
{
    std::map<std::string, int> basic, commands;
    int scripts = 0;
    for (const NodeKind& k : nodeKinds()) {
        if (kindPrivate(k.key)) continue;
        if (k.category == "Command") ++commands[k.group];
        else if (k.category == "User") continue;
        else if (k.category == "Script") ++scripts;
        else ++basic[k.category];
    }
    QStringList out;
    int b = 0, c = 0;
    for (const auto& [cat, n] : basic) b += n;
    for (const auto& [g, n] : commands) c += n;
    out << QStringLiteral("Built-in: %1").arg(b);
    for (const auto& [cat, n] : basic) out << QStringLiteral("  %1: %2").arg(QString::fromStdString(cat)).arg(n);
    out << QStringLiteral("Command nodes: %1").arg(c);
    for (const auto& [g, n] : commands) out << QStringLiteral("  %1: %2").arg(QString::fromStdString(g)).arg(n);
    out << QStringLiteral("Script: %1").arg(scripts);
    for (const NodePack& p : nodePacks())
        out << QStringLiteral("Pack %1: %2 (%3)%4")
                   .arg(QString::fromStdString(p.name))
                   .arg(p.kinds.size())
                   .arg(p.enabled ? QStringLiteral("on") : QStringLiteral("off"))
                   .arg(p.problems.empty() ? QString() : QStringLiteral(", %1 unreadable").arg(p.problems.size()));
    return out;
}

namespace {

class NodePluginListDialog : public QDialog {
public:
    NodePluginListDialog(QWidget* parent, NodeEditorWindow* editor) : QDialog(parent), m_editor(editor)
    {
        setObjectName(QStringLiteral("nodePluginList"));
        setWindowTitle(qtr("Node Kinds and Packs"));
        resize(520, 560);
        auto* v = new QVBoxLayout(this);
        auto* intro = new QLabel(qtr("Every kind of node, by where it comes from. Node packs are folders of script nodes saved as "
                                     "files (.dnnode) in the user nodes folder; they are read when Sophicfire starts. Untick a pack to "
                                     "turn it off."),
                                 this);
        intro->setWordWrap(true);
        v->addWidget(intro);
        m_tree = new QTreeWidget(this);
        m_tree->setObjectName(QStringLiteral("nodeSources"));
        m_tree->setColumnCount(2);
        m_tree->setHeaderLabels({qtr("Source"), qtr("Kinds")});
        m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        v->addWidget(m_tree, 1);
        m_folder = new QLabel(this);
        m_folder->setWordWrap(true);
        m_folder->setTextInteractionFlags(Qt::TextSelectableByMouse);
        v->addWidget(m_folder);
        auto* row = new QHBoxLayout;
        auto* add = new QPushButton(qtr("Add Pack Folder..."), this);
        add->setToolTip(qtr("Copy a folder of .dnnode files into the user nodes folder as a pack."));
        auto* open = new QPushButton(qtr("Open Nodes Folder"), this);
        auto* reload = new QPushButton(qtr("Reload"), this);
        reload->setToolTip(qtr("Read the user nodes folder again (new and changed files)."));
        // Batch 23 (docs/commands/plugins.md): plugins bring node packs too; they are installed and turned on there.
        auto* plugins = new QPushButton(qtr("Plugin Manager..."), this);
        plugins->setToolTip(qtr("Plugins (Python commands and node packs): install, turn on and off, remove."));
        row->addWidget(add);
        row->addWidget(open);
        row->addWidget(reload);
        row->addWidget(plugins);
        connect(plugins, &QPushButton::clicked, this, [] {
            if (pluginManagerOpener()) pluginManagerOpener()();
        });
        row->addStretch();
        auto* close = new QPushButton(qtr("Close"), this);
        row->addWidget(close);
        v->addLayout(row);
        connect(close, &QPushButton::clicked, this, &QDialog::accept);
        connect(reload, &QPushButton::clicked, this, [this] { reloaded(); });
        connect(open, &QPushButton::clicked, this, [] {
            QDir().mkpath(userNodesFolder());
            QDesktopServices::openUrl(QUrl::fromLocalFile(userNodesFolder()));
        });
        connect(add, &QPushButton::clicked, this, [this] { addPack(); });
        connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int col) {
            if (m_filling || col != 0 || !it->data(0, Qt::UserRole).isValid()) return;
            const QString pack = it->data(0, Qt::UserRole).toString();
            QStringList off = QSettings().value(QStringLiteral("nodes/disabledPacks")).toStringList();
            off.removeAll(pack);
            if (it->checkState(0) != Qt::Checked) off << pack;
            QSettings().setValue(QStringLiteral("nodes/disabledPacks"), off);
            reloaded();
        });
        fill();
    }

private:
    void reloaded()
    {
        reloadNodePacks();
        if (m_editor && m_editor->library()) m_editor->library()->refresh();
        fill();
    }

    void addPack()
    {
        const QString from = QFileDialog::getExistingDirectory(this, qtr("A folder of node kind files (.dnnode)"));
        if (from.isEmpty()) return;
        const QDir src(from);
        const QStringList files = src.entryList({QStringLiteral("*.dnnode")}, QDir::Files);
        if (files.isEmpty()) {
            m_folder->setText(qtr("%1 has no .dnnode files.", from));
            return;
        }
        const QString to = QDir(userNodesFolder()).filePath(src.dirName());
        QDir().mkpath(to);
        int copied = 0;
        for (const QString& f : files) {
            QFile::remove(QDir(to).filePath(f));
            copied += QFile::copy(src.filePath(f), QDir(to).filePath(f)) ? 1 : 0;
        }
        reloaded();
        m_folder->setText(qtr("%1 node kinds copied into the pack %2.", copied, src.dirName()));
    }

    void fill()
    {
        m_filling = true;
        m_tree->clear();
        std::map<std::string, std::vector<const NodeKind*>> basic, commands;
        std::vector<const NodeKind*> scripts;
        for (const NodeKind& k : nodeKinds()) {
            if (kindPrivate(k.key) || k.category == "User") continue;
            if (k.category == "Command") commands[k.group].push_back(&k);
            else if (k.category == "Script") scripts.push_back(&k);
            else basic[k.category].push_back(&k);
        }
        auto top = [this](const QString& title, int count) {
            auto* t = new QTreeWidgetItem(m_tree, {title, QString::number(count)});
            QFont f = t->font(0);
            f.setBold(true);
            t->setFont(0, f);
            return t;
        };
        auto names = [this](const std::vector<const NodeKind*>& ks) {
            QStringList l;
            for (const NodeKind* k : ks) l << (m_editor ? m_editor->kindTitle(*k) : QString::fromStdString(k->name));
            return l.join(QStringLiteral(", "));
        };
        int nb = 0, nc = 0;
        for (const auto& [c, ks] : basic) nb += int(ks.size());
        for (const auto& [g, ks] : commands) nc += int(ks.size());
        QTreeWidgetItem* b = top(qtr("Built-in nodes"), nb);
        for (const auto& [c, ks] : basic) {
            auto* it = new QTreeWidgetItem(b, {NodeEditorWindow::nodeWord(c), QString::number(ks.size())});
            it->setToolTip(0, names(ks));
        }
        QTreeWidgetItem* c = top(qtr("Command nodes"), nc);
        for (const auto& [g, ks] : commands) {
            QString word = QString::fromStdString(g);
            if (!word.isEmpty()) word[0] = word[0].toUpper();
            new QTreeWidgetItem(c, {qtr(word.toUtf8().constData()), QString::number(ks.size())});
        }
        QTreeWidgetItem* s = top(qtr("Script nodes (Python)"), int(scripts.size()));
        s->setToolTip(0, names(scripts));
        int nu = 0;
        for (const NodePack& p : nodePacks()) nu += int(p.kinds.size());
        QTreeWidgetItem* u = top(qtr("Node packs (user scripts)"), nu);
        for (const NodePack& p : nodePacks()) {
            const QString name = QString::fromStdString(p.name);
            auto* it = new QTreeWidgetItem(u, {name == QLatin1String(kMyNodesPack) ? qtr("My Nodes") : name, QString::number(p.kinds.size())});
            it->setData(0, Qt::UserRole, name);
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(0, p.enabled ? Qt::Checked : Qt::Unchecked);
            it->setToolTip(0, QString::fromStdString(p.folder));
            for (const std::string& k : p.kinds) {
                const NodeKind* kind = findKind(k);
                auto* row = new QTreeWidgetItem(it, {kind ? QString::fromStdString(kind->name) : QString::fromStdString(k), QString()});
                row->setToolTip(0, QString::fromStdString(userKindDescription(k)));
                if (!p.enabled) row->setForeground(0, QColor(140, 140, 140));
            }
            for (const std::string& pr : p.problems) {
                auto* bad = new QTreeWidgetItem(it, {QString::fromStdString(pr), QString()});
                bad->setForeground(0, QColor(192, 32, 32));
            }
            it->setExpanded(true);
        }
        u->setExpanded(true);
        b->setExpanded(true);
        m_folder->setText(qtr("User nodes folder: %1", QDir::toNativeSeparators(userNodesFolder())));
        m_filling = false;
    }

    NodeEditorWindow* m_editor;
    QTreeWidget* m_tree = nullptr;
    QLabel* m_folder = nullptr;
    bool m_filling = false;
};

}  // namespace

void showNodePluginList(QWidget* parent, NodeEditorWindow* editor)
{
    auto* d = new NodePluginListDialog(parent, editor);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->show();
    d->raise();
}
