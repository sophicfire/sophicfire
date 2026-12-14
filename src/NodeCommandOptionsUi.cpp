// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The user, 2026-12-07: a command node's Options and Steps were free text, and there was no way to know what to write
// (Scale1D stopped at "Origin point"; CurveThroughPt had no way to say Closed). Under Options the side panel now lists
// the command's options as fields (from the structure walked from the command when DNURBS was built, the one
// describe_command shows), and writes Name=Value lines; under Steps it lists the command's prompts in order, with what
// each wants, and can fill in the example answers.
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>

#include <cctype>

#include "Language.h"
#include "NodeEditor.h"
#include "NodeExtras.h"
#include "core/CommandSchema.h"
#include "core/nodes/CommandNodes.h"

using namespace dn::nodes;

namespace {

std::function<const dn::CommandSchema*(const std::string&)>& schemaSource()
{
    static std::function<const dn::CommandSchema*(const std::string&)> f;
    return f;
}

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// What a step wants, in a few words.
QString wantsWords(const dn::SchemaStep& s)
{
    QStringList w;
    for (const std::string& x : s.wants) {
        if (x == "point") w << qtr("a point (x,y,z)");
        else if (x == "number") w << qtr("a number");
        else if (x == "text") w << qtr("text");
        else if (x == "objects") w << qtr("objects (from Geometry)");
        else if (x == "Enter") w << qtr("Enter (an empty line)");
        else w << QString::fromStdString(x);
    }
    return w.join(qtr(" or "));
}

// The walk's answer at a step, as a line for Steps; empty when Geometry gives it (objects) or it is not a plain answer.
std::string exampleLine(const dn::SchemaStep& s, bool& skip)
{
    skip = false;
    for (const std::string& w : s.wants)
        if (w == "objects" || w == "curve" || w == "edges" || w == "faces") {
            skip = true;
            return {};
        }
    const std::string& g = s.given;
    if (g.empty() || g.rfind("the ", 0) == 0 || g.find(' ') != std::string::npos) return {};
    return g;
}

}  // namespace

void setNodeCommandSchemas(std::function<const dn::CommandSchema*(const std::string&)> find) { schemaSource() = std::move(find); }

QWidget* commandInputHelper(NodeEditorWindow* editor, NodeId id, const std::string& command, const std::string& port, QPlainTextEdit* edit,
                            QWidget* parent)
{
    if (!schemaSource() || command.empty() || (port != "Options" && port != "Steps")) return nullptr;
    const dn::CommandSchema* s = schemaSource()(command);
    if (!s) return nullptr;
    QPointer<QPlainTextEdit> box(edit);
    auto setText = [editor, id, port, box](const std::string& text) {
        if (box) box->setPlainText(QString::fromStdString(text));
        editor->edit(qtr("Set Value"), [&] { editor->graph().setValue(id, port, {Value::text(text)}); });
    };

    auto* w = new QWidget(parent);
    w->setObjectName(QString::fromStdString(port) + QStringLiteral(".helper"));
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 2, 0, 0);
    v->setSpacing(2);

    if (port == "Options") {
        std::vector<const dn::SchemaOption*> opts;
        for (const auto& o : s->options)
            if (o.kind != "action") opts.push_back(&o);
        if (opts.empty()) {
            auto* none = new QLabel(qtr("%1 has no options.", QString::fromStdString(s->name)), w);
            none->setStyleSheet(QStringLiteral("color: #667;"));
            v->addWidget(none);
            return w;
        }
        auto* head = new QLabel(qtr("%1's options (left blank: its default):", QString::fromStdString(s->name)), w);
        head->setStyleSheet(QStringLiteral("color: #667;"));
        head->setWordWrap(true);
        v->addWidget(head);
        auto* form = new QFormLayout;
        form->setContentsMargins(0, 0, 0, 0);
        form->setVerticalSpacing(2);
        const std::string now = edit ? edit->toPlainText().toStdString() : std::string();
        std::map<std::string, std::string> given;
        for (const auto& [n, val] : optionLines(now)) given[lowerOf(n)] = val;
        for (const dn::SchemaOption* o : opts) {
            const std::string name = o->name;
            const auto it = given.find(lowerOf(name));
            const QString cur = it == given.end() ? QString() : QString::fromStdString(it->second);
            const QString def = QString::fromStdString(o->def);
            QWidget* field = nullptr;
            if (o->kind == "toggle" || o->kind == "choice") {
                auto* c = new QComboBox(w);
                c->addItem(def.isEmpty() ? qtr("(default)") : qtr("(default: %1)", def), QString());
                for (const std::string& val : o->values) c->addItem(QString::fromStdString(val), QString::fromStdString(val));
                int at = cur.isEmpty() ? 0 : c->findData(cur, Qt::UserRole, Qt::MatchFixedString);
                if (at < 0) {  // a value written by hand, kept
                    c->addItem(cur, cur);
                    at = c->count() - 1;
                }
                c->setCurrentIndex(at);
                QObject::connect(c, qOverload<int>(&QComboBox::activated), w, [box, c, name, setText](int) {
                    setText(withOptionLine(box ? box->toPlainText().toStdString() : std::string(), name, c->currentData().toString().toStdString()));
                });
                field = c;
            } else {
                auto* e = new QLineEdit(cur, w);
                e->setPlaceholderText(def.isEmpty() ? qtr("default") : qtr("default: %1", def));
                QObject::connect(e, &QLineEdit::editingFinished, w, [box, e, name, setText] {
                    const std::string text = box ? box->toPlainText().toStdString() : std::string();
                    const std::string next = withOptionLine(text, name, e->text().trimmed().toStdString());
                    if (next != text) setText(next);
                });
                field = e;
            }
            field->setObjectName(QStringLiteral("option:") + QString::fromStdString(name));
            QString tip = QString::fromStdString(o->kind);
            if (o->remembered == "across runs") tip += qtr(", remembered between runs");
            field->setToolTip(tip);
            form->addRow(QString::fromStdString(name), field);
        }
        v->addLayout(form);
        return w;
    }

    // Steps: the prompts in order, each its own label (a short one wraps right: one long label lost its last line).
    if (s->steps.empty()) return nullptr;
    auto* head = new QLabel(qtr("%1 asks, one line each:", QString::fromStdString(s->name)), w);
    head->setStyleSheet(QStringLiteral("color: #667;"));
    head->setWordWrap(true);
    v->addWidget(head);
    std::vector<std::string> example;
    bool anyExample = false;
    int n = 0;
    for (const dn::SchemaStep& st : s->steps) {
        bool skip = false;
        const std::string ex = exampleLine(st, skip);
        QString row = QStringLiteral("%1. <b>%2</b><br>&nbsp;&nbsp;&nbsp;%3").arg(++n).arg(QString::fromStdString(st.prompt).toHtmlEscaped(), wantsWords(st).toHtmlEscaped());
        if (skip) row += QStringLiteral(" <i>%1</i>").arg(qtr("(given by Geometry: no line)").toHtmlEscaped());
        else if (!ex.empty()) row += QStringLiteral(", <i>%1</i>").arg(qtr("e.g. %1", QString::fromStdString(ex)).toHtmlEscaped());
        if (st.repeats) row += QStringLiteral(" <i>%1</i>").arg(qtr("(repeats; an empty line ends)").toHtmlEscaped());
        auto* l = new QLabel(row, w);
        l->setWordWrap(true);
        l->setObjectName(QStringLiteral("steps.%1").arg(n));
        v->addWidget(l);
        if (!skip) {
            example.push_back(ex);
            anyExample = anyExample || !ex.empty();
        }
    }
    if (anyExample) {
        while (!example.empty() && example.back().empty()) example.pop_back();
        std::string text;
        for (size_t i = 0; i < example.size(); ++i) text += (i ? "\n" : "") + example[i];
        auto* fill = new QPushButton(qtr("Fill In Example"), w);
        fill->setObjectName(QStringLiteral("steps.fill"));
        fill->setToolTip(qtr("Puts the example answers in Steps (from a test run of the command); change them to yours."));
        QObject::connect(fill, &QPushButton::clicked, w, [setText, text] { setText(text); });
        v->addWidget(fill, 0, Qt::AlignRight);
    }
    return w;
}
