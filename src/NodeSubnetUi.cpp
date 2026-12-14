// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 23, node editor card G (docs/commands/nodes.md, 子网): subnets and saved subnet nodes in the editor's menus and
// side panel.
#include "NodeSubnetUi.h"

#include <QInputDialog>

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QCheckBox>
#include <QSpinBox>
#include <QDoubleSpinBox>  // card 44F
#include <QSlider>
#include <QToolButton>
#include <QTableWidget>
#include <QHeaderView>
#include <cmath>
#include <QVBoxLayout>

#include "Language.h"
#include "NodeCanvas.h"
#include "core/nodes/ScriptNode.h"
#include "core/nodes/LoopBlocks.h"
#include "core/nodes/NodeCache.h"
#include "core/nodes/Subnet.h"

using namespace dn::nodes;

namespace {

bool isSubnetOrAsset(const Node* n) { return n && (isSubnetNode(*n) || isAssetKey(n->kind)); }

// Our own colours for saved nodes (0: the default "My Nodes" brown).
struct Swatch {
    const char* name;
    unsigned rgb;
};
const std::vector<Swatch>& swatches()
{
    static const std::vector<Swatch> s = {{QT_TRANSLATE_NOOP("DNURBS", "Default"), 0},     {QT_TRANSLATE_NOOP("DNURBS", "Blue"), 0x3c78c8},
                                          {QT_TRANSLATE_NOOP("DNURBS", "Green"), 0x3c9a5a},     {QT_TRANSLATE_NOOP("DNURBS", "Yellow"), 0xb89a2a},
                                          {QT_TRANSLATE_NOOP("DNURBS", "Orange"), 0xd27a28},    {QT_TRANSLATE_NOOP("DNURBS", "Red"), 0xc04848},
                                          {QT_TRANSLATE_NOOP("DNURBS", "Purple"), 0x8a5cc4},    {QT_TRANSLATE_NOOP("DNURBS", "Teal"), 0x1c96a8},
                                          {QT_TRANSLATE_NOOP("DNURBS", "Grey"), 0x6e747c}};
    return s;
}

QIcon swatchIcon(unsigned rgb)
{
    QPixmap px(14, 14);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QColor(90, 90, 90));
    p.setBrush(rgb ? QColor::fromRgb(QRgb(rgb)) : QColor(150, 104, 56));
    p.drawRoundedRect(QRectF(1, 1, 12, 12), 3, 3);
    return QIcon(px);
}

QPushButton* button(const QString& text, const char* object, QWidget* body)
{
    auto* b = new QPushButton(text, body);
    b->setObjectName(QString::fromLatin1(object));
    return b;
}

}  // namespace

void addSubnetMenu(NodeEditorWindow* editor, QMenu* menu, NodeId at)
{
    const Graph& g = editor->graph();
    menu->addSeparator();
    QAction* make = menu->addAction(qtr("Make Subnet"), editor, [editor] { editor->makeSubnet(); });
    make->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G));
    make->setEnabled(!editor->viewReadOnly());
    const Node* n = g.node(at);
    if (!isSubnetOrAsset(n)) return;
    const bool saved = !isSubnetNode(*n);
    menu->addAction(saved ? qtr("Look Inside") : qtr("Open Subnet"), editor, [editor, at] { editor->enterSubnet(at); })->setShortcut(QKeySequence(Qt::Key_I));
    if (saved) {
        menu->addAction(qtr("Unlock"), editor, [editor, at] { editor->unlockAsset(at); })->setEnabled(!editor->viewReadOnly());
        return;
    }
    menu->addAction(qtr("Explode Subnet"), editor, [editor, at] { editor->explodeSubnet(at); })->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E));
    // Card 38A: a subnet computed again and again (a Loop), or back. Card 43C: or once per piece (For Each), or one side
    // only (Branch).
    const Block block = blockOf(*n);
    const bool loop = block == Block::Loop;
    menu->addAction(loop ? qtr("Make Plain Subnet") : qtr("Make Loop"), editor, [editor, at, loop] {
            editor->edit(loop ? qtr("Make Plain Subnet") : qtr("Make Loop"), [&] { setLoop(editor->graph(), at, !loop); });
            if (!loop)
                editor->say(qtr("A Loop computes its inside again and again: inside, an input and an output of the same name carry a state "
                                "from one iteration to the next; Loop Index and Loop Stop come from the library."));
        })->setEnabled(!editor->viewReadOnly());
    for (const Block b : {Block::ForEach, Block::Branch}) {
        const bool is = block == b;
        const QString word = is ? qtr("Make Plain Subnet") : b == Block::ForEach ? qtr("Make For Each") : qtr("Make Branch");
        menu->addAction(word, editor, [editor, at, b, is, word] {
                editor->edit(word, [&] { setBlock(editor->graph(), at, is ? Block::Subnet : b); });
                if (!is)
                    editor->say(b == Block::ForEach ? qtr("A For Each computes its inside once per piece of Pieces (By: item, branch, connected, group or count); "
                                                          "inside, Piece gives the piece and its index. Each output gathers a branch per piece.")
                                                    : qtr("A Branch computes one side of its inside: each Choose inside passes If True or If False on by "
                                                          "Condition, and the other side is not computed."));
            })->setEnabled(!editor->viewReadOnly());
    }
    // Card 44B: Cache to Disk, and its Clear Cache.
    {
        const bool is = block == Block::Cache;
        const QString word = is ? qtr("Make Plain Subnet") : qtr("Make Cache to Disk");
        menu->addAction(word, editor, [editor, at, is, word] {
                editor->edit(word, [&] { setBlock(editor->graph(), at, is ? Block::Subnet : Block::Cache); });
                if (!is)
                    editor->say(qtr("A Cache to Disk computes its inside once and keeps the outputs in a file; with the same inputs and inside "
                                    "it reads the file instead of computing. Clear Cache makes it compute again."));
            })->setEnabled(!editor->viewReadOnly());
        if (is)
            menu->addAction(qtr("Clear Cache"), editor, [editor, at] {
                    editor->edit(qtr("Clear Cache"), [&] { clearCache(editor->graph(), at); });
                    editor->say(qtr("The cache file is removed; the node computes its inside again."));
                })->setEnabled(!editor->viewReadOnly());
    }
    if (block == Block::Loop || block == Block::ForEach) {
        menu->addAction(qtr("Show Iteration..."), editor, [editor, at] {
                const Node* m = editor->graph().node(at);
                if (!m) return;
                bool ok = false;
                const int was = QString::fromStdString(m->prop(kSubnetShowProp, "-1")).toInt();
                const int v = QInputDialog::getInt(editor, qtr("Show Iteration"),
                                                   qtr("Which iteration's inside to keep and show (0 is the first; -1: the last, or the first that failed):"), was, -1,
                                                   1000000, 1, &ok);
                if (!ok || v == was) return;
                editor->edit(qtr("Show Iteration"), [&] { editor->graph().setProp(at, kSubnetShowProp, v < 0 ? std::string() : std::to_string(v)); });
            })->setEnabled(!editor->viewReadOnly());
    }
    menu->addAction(qtr("Save as My Node..."), editor, [editor, at] { saveSubnetAsAsset(editor, at); });
}

// ---------------------------------------------------------------- card 44F: the parameter table

namespace {
enum ParamColumn { PShow, PName, PLabel, PGroup, PDescription, PMin, PMax, PDefault, PColumns };
constexpr int kNodeRole = Qt::UserRole + 1, kPortRole = Qt::UserRole + 2, kTypeRole = Qt::UserRole + 3, kWhereRole = Qt::UserRole + 4;
QString num(double x) { return QString::number(x, 'g', 12); }
}  // namespace

QTableWidget* assetParamTable(const Graph& inner, const std::vector<AssetParam>& chosen, QWidget* parent)
{
    auto* t = new QTableWidget(0, PColumns, parent);
    t->setObjectName(QStringLiteral("assetParamTable"));
    t->setHorizontalHeaderLabels({qtr("Show"), qtr("Name"), qtr("Label"), qtr("Group"), qtr("Description"), qtr("Min"), qtr("Max"), qtr("Default")});
    t->verticalHeader()->setVisible(false);
    t->horizontalHeader()->setStretchLastSection(true);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    // The chosen ones first (their order), then the other candidates.
    std::vector<AssetParam> rows = chosen;
    for (const AssetParam& c : assetParamCandidates(inner))
        if (std::none_of(chosen.begin(), chosen.end(), [&](const AssetParam& p) { return p.node == c.node && p.port == c.port; })) rows.push_back(c);
    for (size_t r = 0; r < rows.size(); ++r) {
        const AssetParam& p = rows[r];
        const bool on = r < chosen.size();
        t->insertRow(int(r));
        auto* show = new QTableWidgetItem;
        show->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        show->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        show->setData(kNodeRole, qulonglong(p.node));
        show->setData(kPortRole, QString::fromStdString(p.port));
        show->setData(kTypeRole, int(p.type));
        const Node* n = inner.node(p.node);
        const QString where = n ? QStringLiteral("%1 · %2").arg(QString::fromStdString(subnetTitle(*n).empty() ? n->kind : subnetTitle(*n)),
                                                                 NodeEditorWindow::nodeWord(p.port))
                                : QString();
        show->setData(kWhereRole, where);
        show->setToolTip(qtr("Inside: %1 (%2)", where, NodeEditorWindow::nodeWord(typeName(p.type))));
        t->setItem(int(r), PShow, show);
        auto text = [&](int col, const QString& s) { t->setItem(int(r), col, new QTableWidgetItem(s)); };
        text(PName, QString::fromStdString(p.name));
        text(PLabel, QString::fromStdString(p.label));
        text(PGroup, QString::fromStdString(p.group));
        text(PDescription, QString::fromStdString(p.description));
        text(PMin, p.ranged ? num(p.min) : QString());
        text(PMax, p.ranged ? num(p.max) : QString());
        QStringList d;
        for (const Value& v : p.defaults) d << QString::fromStdString(toText(v));
        text(PDefault, d.join(QStringLiteral("; ")));
        if (!p.description.empty() || p.decimals >= 0) t->item(int(r), PName)->setData(Qt::UserRole, p.decimals);
    }
    t->resizeColumnsToContents();
    return t;
}

std::vector<AssetParam> assetParamsFromTable(const QTableWidget* t)
{
    std::vector<AssetParam> out;
    for (int r = 0; r < t->rowCount(); ++r) {
        const QTableWidgetItem* show = t->item(r, PShow);
        if (!show || show->checkState() != Qt::Checked) continue;
        auto cell = [&](int col) { return t->item(r, col) ? t->item(r, col)->text().trimmed() : QString(); };
        AssetParam p;
        p.node = NodeId(show->data(kNodeRole).toULongLong());
        p.port = show->data(kPortRole).toString().toStdString();
        p.type = Type(show->data(kTypeRole).toInt());
        p.name = cell(PName).toStdString();
        p.label = cell(PLabel).toStdString();
        p.group = cell(PGroup).toStdString();
        p.description = cell(PDescription).toStdString();
        bool a = false, b = false;
        const double lo = cell(PMin).toDouble(&a), hi = cell(PMax).toDouble(&b);
        if (a && b) p.ranged = true, p.min = lo, p.max = hi;
        const QVariant dec = t->item(r, PName) ? t->item(r, PName)->data(Qt::UserRole) : QVariant();
        p.decimals = dec.isValid() ? dec.toInt() : -1;
        for (const QString& x : cell(PDefault).split(u';', Qt::SkipEmptyParts))
            if (const auto c = convert(readInput(x.trimmed().toStdString()), p.type)) p.defaults.push_back(*c);
        out.push_back(std::move(p));
    }
    return out;
}

void moveAssetParamRow(QTableWidget* t, int by)
{
    const int r = t->currentRow(), to = r + by;
    if (r < 0 || to < 0 || to >= t->rowCount()) return;
    for (int c = 0; c < t->columnCount(); ++c) {
        QTableWidgetItem* a = t->takeItem(r, c);
        QTableWidgetItem* b = t->takeItem(to, c);
        t->setItem(r, c, b);
        t->setItem(to, c, a);
    }
    t->setCurrentCell(to, t->currentColumn() < 0 ? 0 : t->currentColumn());
}

std::optional<NodeEditorWindow::AssetInfo> askAssetInfo(NodeEditorWindow* editor, NodeId id, bool* useHere)
{
    const Graph& g = editor->graph();
    const Node* n = g.node(id);
    if (!n) return std::nullopt;
    NodeEditorWindow::AssetInfo info;
    info.name = QString::fromStdString(n->prop("name", "Subnet"));
    // Unlocked from a saved node: its details to start from (saving under the same name changes that node).
    std::optional<SubnetAsset> from;
    const std::string origin = n->prop("asset.from");
    if (!origin.empty()) from = assetOf(origin.substr(0, origin.rfind(" v")));
    if (from) {
        info.category = QString::fromStdString(from->category);
        info.description = QString::fromStdString(from->description);
        info.colour = from->colour;
    }
    QDialog d(editor);
    d.setWindowTitle(qtr("Save as My Node"));
    auto* form = new QFormLayout(&d);
    auto* name = new QLineEdit(info.name, &d);
    name->setObjectName(QStringLiteral("assetName"));
    auto* category = new QComboBox(&d);
    category->setEditable(true);
    category->setObjectName(QStringLiteral("assetCategory"));
    for (const std::string& c : basicCategories()) category->addItem(NodeEditorWindow::nodeWord(c));
    category->setCurrentText(info.category.isEmpty() ? qtr("My Nodes") : info.category);
    auto* description = new QPlainTextEdit(info.description, &d);
    description->setObjectName(QStringLiteral("assetDescription"));
    description->setFixedHeight(64);
    description->setPlaceholderText(qtr("What it does, in a line or two (shown in the node library and its help)"));
    auto* colour = new QComboBox(&d);
    colour->setObjectName(QStringLiteral("assetColour"));
    for (const Swatch& s : swatches()) {
        colour->addItem(swatchIcon(s.rgb), qtr(s.name), s.rgb);
        if (s.rgb == info.colour) colour->setCurrentIndex(colour->count() - 1);
    }
    auto* version = new QSpinBox(&d);
    version->setObjectName(QStringLiteral("assetVersion"));
    version->setRange(1, 9999);
    const std::string file = kindFileName(info.name.toStdString());
    const auto old = assetOf(std::string("user:") + kMyNodesPack + "/" + file.substr(0, file.size() - 7));
    version->setValue(old ? old->version + 1 : 1);
    QObject::connect(name, &QLineEdit::textChanged, version, [version](const QString& t) {
        const std::string f = kindFileName(t.trimmed().toStdString());
        const auto o = assetOf(std::string("user:") + kMyNodesPack + "/" + f.substr(0, f.size() - 7));
        version->setValue(o ? o->version + 1 : 1);
    });
    // Card 44F: which inputs inside it shows as its parameters, in what order, with labels, groups, descriptions, ranges and
    // defaults (the ones it had ticked).
    Graph inner;
    std::vector<AssetParam> had;
    if (innerGraphOf(g, id, inner)) {
        if (const auto own = assetOf(n->kind)) had = own->params;
        else if (from) had = from->params;
        had.erase(std::remove_if(had.begin(), had.end(), [&](const AssetParam& p) {
                      const NodeKind* k = inner.kindOf(p.node);
                      return !k || !k->input(p.port);
                  }), had.end());
    }
    auto* table = assetParamTable(inner, had, &d);
    table->setMinimumHeight(150);
    auto* paramBox = new QWidget(&d);
    auto* pl = new QVBoxLayout(paramBox);
    pl->setContentsMargins(0, 0, 0, 0);
    pl->addWidget(table);
    auto* moves = new QHBoxLayout;
    auto* up = new QPushButton(qtr("Up"), paramBox);
    auto* down = new QPushButton(qtr("Down"), paramBox);
    QObject::connect(up, &QPushButton::clicked, table, [table] { moveAssetParamRow(table, -1); });
    QObject::connect(down, &QPushButton::clicked, table, [table] { moveAssetParamRow(table, 1); });
    moves->addWidget(up);
    moves->addWidget(down);
    auto* hint = new QLabel(qtr("Ticked inputs show on the saved node as its parameters, top to bottom, under their groups."), paramBox);
    hint->setStyleSheet(QStringLiteral("color: #667;"));
    moves->addWidget(hint, 1);
    pl->addLayout(moves);
    d.resize(760, 560);
    auto* use = new QCheckBox(qtr("Use the saved node here (this subnet becomes one of it)"), &d);
    use->setObjectName(QStringLiteral("assetUseHere"));
    use->setChecked(true);
    form->addRow(qtr("Name"), name);
    form->addRow(qtr("Category"), category);
    form->addRow(qtr("Description"), description);
    form->addRow(qtr("Colour"), colour);
    form->addRow(qtr("Version"), version);
    form->addRow(qtr("Parameters"), paramBox);
    form->addRow(use);
    auto* note = new QLabel(qtr("Saved in My Nodes (the user nodes folder). Saving again under the same name changes every node of it."), &d);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color: #667;"));
    form->addRow(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &d);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    if (d.exec() != QDialog::Accepted || name->text().trimmed().isEmpty()) return std::nullopt;
    info.name = name->text().trimmed();
    info.category = category->currentText().trimmed();
    info.description = description->toPlainText().trimmed();
    info.colour = colour->currentData().toUInt();
    info.version = version->value();
    info.params = assetParamsFromTable(table);  // card 44F
    info.paramsGiven = true;
    if (useHere) *useHere = use->isChecked();
    return info;
}

void saveSubnetAsAsset(NodeEditorWindow* editor, NodeId id)
{
    bool useHere = true;
    const auto info = askAssetInfo(editor, id, &useHere);
    if (!info) return;
    QString error;
    if (editor->saveAsAsset(id, *info, useHere, &error).isEmpty()) editor->say(qtr("Could not save it: %1", error));
}

// Card 44F: a saved node's parameter panel: its parameters under their groups, each with its label, a field fit to its type
// and range (a slider beside the number when it has one), its description under it, and Reset (to the default).
void addAssetParamRows(NodeEditorWindow* editor, NodeId id, const SubnetAsset& a, QVBoxLayout* v, QWidget* body)
{
    const Graph& g = editor->graph();
    const bool readOnly = editor->viewReadOnly();
    auto* box = new QWidget(body);
    box->setObjectName(QStringLiteral("assetParams"));
    auto* bv = new QVBoxLayout(box);
    bv->setContentsMargins(0, 6, 0, 0);
    bv->setSpacing(4);
    auto* head = new QLabel(QStringLiteral("<b>%1</b>").arg(qtr("Parameters")), box);
    bv->addWidget(head);
    std::vector<std::string> groups;
    for (const AssetParam& p : a.params)
        if (std::find(groups.begin(), groups.end(), p.group) == groups.end()) groups.push_back(p.group);
    auto set = [editor, id](const std::string& port, Data d) {
        editor->edit(qtr("Set Value"), [&] { editor->graph().setValue(id, port, std::move(d)); });
    };
    for (const std::string& group : groups) {
        if (!group.empty() || groups.size() > 1) {
            auto* gl = new QLabel(QString::fromStdString(group.empty() ? std::string("General") : group), box);
            gl->setObjectName(QStringLiteral("paramGroup:%1").arg(QString::fromStdString(group)));
            gl->setStyleSheet(QStringLiteral("color: #445; font-weight: bold; border-bottom: 1px solid #ccd; margin-top: 4px;"));
            bv->addWidget(gl);
        }
        auto* form = new QFormLayout;
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        for (const AssetParam& p : a.params) {
            if (p.group != group) continue;
            const QString label = QString::fromStdString(p.label.empty() ? p.name : p.label);
            const QString object = QStringLiteral("param:%1").arg(QString::fromStdString(p.name));
            const std::string port = p.name;
            QWidget* field = nullptr;
            if (const auto wires = g.linksInto(id, p.name); !wires.empty()) {
                auto* from = new QLabel(qtr("linked"), box);
                from->setStyleSheet(QStringLiteral("color: #667;"));
                field = from;
            } else {
                const Data d = g.inputData(id, p.name);
                const Value now = d.empty() ? Value::number(0) : d[0];
                if (p.type == Type::Boolean) {
                    auto* cb = new QCheckBox(box);
                    cb->setChecked(now.asBoolean() && *now.asBoolean());
                    QObject::connect(cb, &QCheckBox::toggled, box, [set, port](bool on) { set(port, {Value::boolean(on)}); });
                    field = cb;
                } else if ((p.type == Type::Number || p.type == Type::Integer) && p.ranged && d.size() <= 1) {
                    const bool integer = p.type == Type::Integer;
                    const auto num = convert(now, Type::Number);
                    const double x = num && num->asNumber() ? *num->asNumber() : p.min;
                    const int places = integer ? 0 : p.decimals >= 0 ? p.decimals : 3;
                    auto* row = new QWidget(box);
                    auto* hl = new QHBoxLayout(row);
                    hl->setContentsMargins(0, 0, 0, 0);
                    auto* slider = new QSlider(Qt::Horizontal, row);
                    slider->setObjectName(object + QStringLiteral(":slider"));
                    slider->setRange(0, 1000);
                    const double span = p.max - p.min;
                    slider->setValue(span > 0 ? int(std::lround((x - p.min) / span * 1000)) : 0);
                    auto* spin = new QDoubleSpinBox(row);
                    spin->setObjectName(object);
                    spin->setDecimals(places);
                    spin->setRange(p.min, p.max);
                    spin->setValue(x);
                    spin->setKeyboardTracking(false);
                    hl->addWidget(slider, 1);
                    hl->addWidget(spin);
                    auto write = [set, port, integer](double value) {
                        set(port, {integer ? Value::integer((long long)std::llround(value)) : Value::number(value)});
                    };
                    QObject::connect(spin, qOverload<double>(&QDoubleSpinBox::valueChanged), row, [write](double value) { write(value); });
                    QObject::connect(slider, &QSlider::sliderReleased, row, [slider, spin, p] {
                        const double value = p.min + (p.max - p.min) * slider->value() / 1000.0;
                        spin->setValue(value);  // writes it
                    });
                    field = row;
                } else {
                    QStringList parts;
                    for (const Value& x : d) parts << QString::fromStdString(toText(x));
                    auto* edit = new QLineEdit(parts.join(QStringLiteral("; ")), box);
                    edit->setObjectName(object);
                    const Type type = p.type;
                    QObject::connect(edit, &QLineEdit::editingFinished, box, [set, port, type, edit] {
                        Data values;
                        for (const QString& t : edit->text().split(u';', Qt::SkipEmptyParts))
                            if (const auto c = convert(readInput(t.trimmed().toStdString()), type)) values.push_back(*c);
                        set(port, values);
                    });
                    field = edit;
                }
                field->setEnabled(!readOnly);
            }
            if (field->objectName().isEmpty()) field->setObjectName(object);
            QString tip = QString::fromStdString(p.description);
            if (p.ranged) tip += (tip.isEmpty() ? QString() : QStringLiteral("\n")) + qtr("From %1 to %2", p.min, p.max);
            QStringList dt;
            for (const Value& x : p.defaults) dt << QString::fromStdString(toText(x));
            if (!dt.isEmpty()) tip += (tip.isEmpty() ? QString() : QStringLiteral("\n")) + qtr("Default: %1", dt.join(QStringLiteral("; ")));
            auto* name = new QLabel(label, box);
            name->setToolTip(tip);
            field->setToolTip(tip);
            auto* reset = new QToolButton(box);
            reset->setObjectName(object + QStringLiteral(":reset"));
            reset->setText(QStringLiteral("\u21ba"));
            reset->setToolTip(qtr("Back to its default"));
            reset->setAutoRaise(true);
            reset->setEnabled(!readOnly && g.linksInto(id, p.name).empty());
            QObject::connect(reset, &QToolButton::clicked, box, [editor, id, port] {
                editor->edit(qtr("Reset Value"), [&] { editor->graph().resetValue(id, port); });
            });
            auto* cell = new QWidget(box);
            auto* cl = new QVBoxLayout(cell);
            cl->setContentsMargins(0, 0, 0, 0);
            cl->setSpacing(1);
            auto* top = new QHBoxLayout;
            top->addWidget(field, 1);
            top->addWidget(reset);
            cl->addLayout(top);
            if (!p.description.empty()) {
                auto* what = new QLabel(QString::fromStdString(p.description), cell);
                what->setWordWrap(true);
                what->setStyleSheet(QStringLiteral("color: #778; font-size: 11px;"));
                cl->addWidget(what);
            }
            form->addRow(name, cell);
        }
        bv->addLayout(form);
    }
    v->addWidget(box);
}

void addSubnetInspectorRows(NodeEditorWindow* editor, NodeId id, QVBoxLayout* v, QWidget* body)
{
    const Graph& g = editor->graph();
    const Node* n = g.node(id);
    if (!n) return;
    const bool readOnly = editor->viewReadOnly();
    if (isSubnetIo(*n)) {
        // Inside a subnet: this port's name and type.
        auto* form = new QFormLayout;
        auto* name = new QLineEdit(QString::fromStdString(n->prop("name")), body);
        name->setObjectName(QStringLiteral("ioName"));
        name->setEnabled(!readOnly);
        QObject::connect(name, &QLineEdit::editingFinished, body, [editor, id, name] { editor->renameSubnetIo(id, name->text()); });
        form->addRow(qtr("Port name"), name);
        auto* type = new QComboBox(body);
        type->setObjectName(QStringLiteral("ioType"));
        for (Type t : {Type::Any, Type::Number, Type::Integer, Type::Boolean, Type::Text, Type::Point, Type::Vector, Type::Plane, Type::Geometry})
            type->addItem(NodeEditorWindow::nodeWord(typeName(t)), int(t));
        type->setCurrentIndex(std::max(0, type->findData(int(typeFromName(n->prop("type", "Any"))))));
        type->setEnabled(!readOnly);
        QObject::connect(type, &QComboBox::activated, body, [editor, id, type] { editor->setSubnetIoType(id, Type(type->currentData().toInt())); });
        form->addRow(qtr("Port type"), type);
        v->addLayout(form);
        auto* hint = new QLabel((n->kind == kSubnetInput ? qtr("What comes into the subnet's input of this name comes out here.")
                                                         : qtr("What comes in here goes out of the subnet's output of this name.")) +
                                    QLatin1Char(' ') +
                                    qtr("In a Loop, an input and an output of the same name are a state: each iteration starts from what the "
                                        "output gave the one before."),
                                body);
        hint->setWordWrap(true);
        hint->setStyleSheet(QStringLiteral("color: #667;"));
        v->addWidget(hint);
        return;
    }
    if (!isSubnetOrAsset(n)) return;
    const NodeKind* k = g.kindOf(id);
    if (isAssetKey(n->kind)) {
        const auto a = assetOf(n->kind);
        QString text = qtr("Saved node (My Nodes), version %1", a ? a->version : 1);
        // Card 44F: on an earlier version than the kind's latest: say so, and offer the update.
        int was = 0;
        QPushButton* upd = nullptr;
        const std::string base = assetBaseKey(n->kind, &was);
        if (const int latest = was ? assetVersion(base) : 0; latest > was) {
            text += QStringLiteral("<br><span style='color:#a06000'>%1</span>")
                        .arg(qtr("Opened as it was saved; the latest version is %1.", latest).toHtmlEscaped());
            upd = button(qtr("Update to Version %1", latest), "assetUpdate", body);
            upd->setEnabled(!readOnly);
            QObject::connect(upd, &QPushButton::clicked, body, [editor, id] { editor->updateAssetNodes({id}); });
        }
        if (a && !a->category.empty()) text += QStringLiteral(" · ") + QString::fromStdString(a->category);
        if (a && !a->description.empty()) text += QStringLiteral("<br>") + QString::fromStdString(a->description).toHtmlEscaped();
        auto* info = new QLabel(text, body);
        info->setWordWrap(true);
        info->setObjectName(QStringLiteral("assetInfo"));
        v->addWidget(info);
        if (upd) v->addWidget(upd, 0, Qt::AlignLeft);
        auto* row = new QHBoxLayout;
        auto* look = button(qtr("Look Inside"), "subnetOpen", body);
        QObject::connect(look, &QPushButton::clicked, body, [editor, id] { editor->enterSubnet(id); });
        auto* unlock = button(qtr("Unlock"), "assetUnlock", body);
        unlock->setToolTip(qtr("Make this node a subnet of its own, to change it here (the saved node and its other uses stay)."));
        unlock->setEnabled(!readOnly);
        QObject::connect(unlock, &QPushButton::clicked, body, [editor, id] { editor->unlockAsset(id); });
        row->addWidget(look);
        row->addWidget(unlock);
        row->addStretch();
        v->addLayout(row);
        if (a && !a->params.empty()) addAssetParamRows(editor, id, *a, v, body);  // card 44F
        return;
    }
    auto* form = new QFormLayout;
    auto* name = new QLineEdit(QString::fromStdString(n->prop("name", "Subnet")), body);
    name->setObjectName(QStringLiteral("subnetName"));
    name->setEnabled(!readOnly);
    QObject::connect(name, &QLineEdit::editingFinished, body, [editor, id, name] { editor->renameSubnet(id, name->text()); });
    form->addRow(qtr("Subnet name"), name);
    // Its ports, to rename (the Subnet Input / Output nodes inside follow, and the links outside).
    for (int side = 0; k && side < 2; ++side) {
        const auto& ports = side == 0 ? k->inputs : k->outputs;
        for (const Port& p : ports) {
            auto* port = new QLineEdit(QString::fromStdString(p.name), body);
            port->setObjectName(QStringLiteral("%1:%2").arg(side == 0 ? u"in" : u"out", QString::fromStdString(p.name)));
            port->setToolTip(NodeEditorWindow::nodeWord(typeName(p.type)));
            port->setEnabled(!readOnly);
            const QString from = QString::fromStdString(p.name);
            const bool output = side == 1;
            QObject::connect(port, &QLineEdit::editingFinished, body, [editor, id, output, from, port] {
                if (port->text().trimmed() != from && !editor->renameSubnetPort(id, output, from, port->text())) port->setText(from);
            });
            form->addRow(side == 0 ? qtr("Input") : qtr("Output"), port);
        }
    }
    v->addLayout(form);
    if (const std::string origin = n->prop("asset.from"); !origin.empty()) {
        auto* note = new QLabel(qtr("Unlocked from the saved node %1", QString::fromStdString(origin)), body);
        note->setWordWrap(true);
        note->setStyleSheet(QStringLiteral("color: #667;"));
        v->addWidget(note);
    }
    auto* row = new QHBoxLayout;
    auto* open = button(qtr("Open"), "subnetOpen", body);
    open->setToolTip(qtr("Go inside (double-click the node, or I); U comes back"));
    QObject::connect(open, &QPushButton::clicked, body, [editor, id] { editor->enterSubnet(id); });
    auto* explode = button(qtr("Explode"), "subnetExplode", body);
    explode->setToolTip(qtr("Put its nodes back in its place (Cmd+Shift+E)"));
    explode->setEnabled(!readOnly);
    QObject::connect(explode, &QPushButton::clicked, body, [editor, id] { editor->explodeSubnet(id); });
    auto* save = button(qtr("Save as My Node..."), "subnetSaveAsset", body);
    save->setEnabled(!readOnly);
    QObject::connect(save, &QPushButton::clicked, body, [editor, id] { saveSubnetAsAsset(editor, id); });
    row->addWidget(open);
    row->addWidget(explode);
    row->addStretch();
    v->addLayout(row);
    v->addWidget(save, 0, Qt::AlignLeft);
}
