// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DCUT-3: a command's options as a panel of icon buttons and value fields (CommandOptionsPanel.h).
#include "CommandOptionsPanel.h"

#include <QComboBox>
#include <QFile>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>
#include <QVBoxLayout>

#include "Language.h"
#include "PlaceholderIcon.h"

namespace {
constexpr int kButtonsPerRow = 7;  // 7 x 34 px fits the right column at its narrowest; wider rows wrap under the first

QString lowered(const QString& s) { return s.trimmed().toLower(); }

// "Yes", "No", "0", "" and the item's own "off" word count as off.
bool offWord(const QString& v) { return v.isEmpty() || lowered(v) == u"no" || lowered(v) == u"none" || lowered(v) == u"off" || v.trimmed() == u"0"; }

// A combo box's entry by its value, any case (card DCUT-4: Yes / No next to X / Y).
int findChoice(const QComboBox* c, const QString& v)
{
    for (int i = 0; i < c->count(); ++i)
        if (c->itemData(i).toString().compare(v.trimmed(), Qt::CaseInsensitive) == 0) return i;
    return -1;
}

}  // namespace

QJsonObject CommandOptionsPanel::layoutFor(const QString& command)
{
    QFile f(QStringLiteral(":/command_panels/%1.json").arg(command));
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

CommandOptionsPanel::CommandOptionsPanel(const QJsonObject& layout, Hooks hooks, QWidget* parent) : QScrollArea(parent), m_hooks(std::move(hooks))
{
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);  // fits the column's width; scrolls only down
    build(layout);
}

QToolButton* CommandOptionsPanel::makeButton(QWidget* parent, const QString& icon, const QString& tip, const QString& name)
{
    auto* b = new QToolButton(parent);
    b->setObjectName(name);
    b->setAutoRaise(true);
    b->setCheckable(true);
    b->setIconSize(QSize(24, 24));
    b->setFixedSize(32, 32);
    if (!icon.isEmpty())
        b->setIcon(PlaceholderIcon::hasArtwork(icon) ? PlaceholderIcon::forCommand(icon, tip, true) : PlaceholderIcon::make(tip, false));
    b->setToolTip(tip);
    b->setProperty("dnIcon", icon);
    return b;
}

void CommandOptionsPanel::build(const QJsonObject& layout)
{
    m_command = layout.value(QStringLiteral("command")).toString();
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("commandPanelPage"));
    // The chosen value stands out: a light red ground and the accent's border (the icons' own red, docs/图标规范.md).
    page->setStyleSheet(QStringLiteral("QToolButton:checked { background: #FBE3DC; border: 1px solid #E8472B; border-radius: 4px; }"
                                       "QLabel#commandPanelGroup { color: #555; font-weight: 600; margin-top: 6px; }"));
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(8, 6, 8, 8);
    v->setSpacing(2);
    auto* title = new QLabel(qtr(layout.value(QStringLiteral("title")).toString()), page);
    QFont tf = title->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() + 1);
    title->setFont(tf);
    v->addWidget(title);
    m_state = new QLabel(page);
    m_state->setObjectName(QStringLiteral("commandPanelState"));
    m_state->setWordWrap(true);
    m_state->setStyleSheet(QStringLiteral("color: #666;"));
    v->addWidget(m_state);
    const QString prefix = m_command.toLower();
    for (const QJsonValue& gv : layout.value(QStringLiteral("groups")).toArray()) {
        const QJsonObject g = gv.toObject();
        if (const QString t = g.value(QStringLiteral("title")).toString(); !t.isEmpty()) {
            auto* l = new QLabel(qtr(t), page);
            l->setObjectName(QStringLiteral("commandPanelGroup"));
            v->addWidget(l);
        }
        // Buttons flow in rows of up to seven, every row packed to the left with the same spacing (so the buttons of
        // a wrapped row stand under those above); a field or a switch's fields take a row of their own.
        auto* rows = new QVBoxLayout;
        rows->setSpacing(2);
        QHBoxLayout* row = nullptr;
        int inRow = 0;
        auto newRow = [&] {
            if (row) row->addStretch(1);
            row = new QHBoxLayout;
            row->setSpacing(2);
            row->setContentsMargins(0, 0, 0, 0);
            rows->addLayout(row);
            inRow = 0;
        };
        auto addButton = [&](QToolButton* b) {
            if (!row || inRow >= kButtonsPerRow) newRow();
            row->addWidget(b);
            ++inRow;
        };
        auto closeRow = [&] {
            if (row) row->addStretch(1);
            row = nullptr;
        };
        for (const QJsonValue& iv : g.value(QStringLiteral("items")).toArray()) {
            const QJsonObject o = iv.toObject();
            Item it;
            it.option = o.value(QStringLiteral("option")).toString();
            it.kind = o.value(QStringLiteral("kind")).toString();
            it.off = o.value(QStringLiteral("off")).toString();
            it.action = o.value(QStringLiteral("action")).toString();
            const QString key = it.option.isEmpty() ? it.action : it.option;
            const QString tip = qtr(o.value(QStringLiteral("tip")).toString());
            const QString icon = o.value(QStringLiteral("icon")).toString();
            auto label = [&](const QString& text) {
                auto* l = new QLabel(qtr(text), page);
                l->setMinimumWidth(10);
                return l;
            };
            if (it.kind == u"choice" || it.kind == u"flags") {
                for (const QJsonValue& cv : o.value(it.kind == u"choice" ? QStringLiteral("values") : QStringLiteral("flags")).toArray()) {
                    const QJsonObject c = cv.toObject();
                    const QString value = c.value(QStringLiteral("value")).toString();
                    auto* b = makeButton(page, c.value(QStringLiteral("icon")).toString(), qtr(c.value(QStringLiteral("tip")).toString()),
                                         QStringLiteral("%1_%2_%3").arg(prefix, key, value));
                    it.buttons[value] = b;
                    addButton(b);
                    const QString opt = it.option;
                    connect(b, &QToolButton::clicked, this, [this, opt, value] { click(opt, value); });
                }
                if (o.value(QStringLiteral("own_row")).toBool()) closeRow();
            } else if (it.kind == u"preset") {
                // Card DCUT-4: one button setting several options at once (its "set": Name=Value words), then you draw.
                it.action = o.value(QStringLiteral("preset")).toString();
                it.set = o.value(QStringLiteral("set")).toString();
                auto* b = makeButton(page, icon, tip, QStringLiteral("%1_preset_%2").arg(prefix, it.action));
                it.buttons[QString()] = b;
                addButton(b);
                const QString name = it.action;
                connect(b, &QToolButton::clicked, this, [this, name] { click(name); });
            } else if (it.kind == u"toggle" || it.kind == u"action") {
                auto* b = makeButton(page, icon, tip, QStringLiteral("%1_%2").arg(prefix, key));
                if (it.kind == u"action") b->setCheckable(false);
                it.buttons[QString()] = b;
                addButton(b);
                connect(b, &QToolButton::clicked, this, [this, key] { click(key); });
            } else if (it.kind == u"number" || it.kind == u"text" || it.kind == u"depth") {
                closeRow();
                newRow();
                row->addWidget(label(o.value(QStringLiteral("label")).toString()));
                it.field = new QLineEdit(page);
                it.field->setObjectName(QStringLiteral("%1_%2_field").arg(prefix, key));
                it.field->setToolTip(tip);
                it.field->setMaximumWidth(80);
                row->addWidget(it.field);
                const QString opt = it.option;
                QLineEdit* fe = it.field;
                connect(fe, &QLineEdit::returnPressed, this, [this, opt, fe] { edit(opt, {}, fe->text()); });
                if (it.kind == u"depth")
                    for (const QJsonValue& cv : o.value(QStringLiteral("values")).toArray()) {
                        const QJsonObject c = cv.toObject();
                        const QString value = c.value(QStringLiteral("value")).toString();
                        auto* b = makeButton(page, c.value(QStringLiteral("icon")).toString(), qtr(c.value(QStringLiteral("tip")).toString()),
                                             QStringLiteral("%1_%2_%3").arg(prefix, key, value));
                        it.buttons[value] = b;
                        row->addWidget(b);
                        connect(b, &QToolButton::clicked, this, [this, opt, value] { click(opt, value); });
                    }
                closeRow();
            } else if (it.kind == u"switch") {
                closeRow();
                newRow();
                auto* b = makeButton(page, icon, tip, QStringLiteral("%1_%2").arg(prefix, key));
                it.buttons[QString()] = b;
                row->addWidget(b);
                const QString opt = it.option;
                connect(b, &QToolButton::clicked, this, [this, opt] { click(opt); });
                for (const QJsonValue& fv : o.value(QStringLiteral("fields")).toArray()) {
                    const QJsonObject fo = fv.toObject();
                    Field f;
                    f.name = fo.value(QStringLiteral("name")).toString();
                    f.fallback = fo.value(QStringLiteral("default")).toString();
                    const QString ftip = qtr(fo.value(QStringLiteral("tip")).toString());
                    if (const QString l = fo.value(QStringLiteral("label")).toString(); !l.isEmpty()) row->addWidget(label(l));
                    if (fo.contains(QStringLiteral("choices"))) {
                        f.combo = new QComboBox(page);
                        f.combo->setObjectName(QStringLiteral("%1_%2_%3").arg(prefix, key, f.name));
                        for (const QJsonValue& c : fo.value(QStringLiteral("choices")).toArray()) f.combo->addItem(c.toString(), c.toString());
                        f.combo->setToolTip(ftip);
                        row->addWidget(f.combo);
                        const QString fname = f.name;
                        QComboBox* cb = f.combo;
                        connect(cb, &QComboBox::activated, this, [this, opt, fname, cb] { edit(opt, fname, cb->currentData().toString()); });
                    } else {
                        f.edit = new QLineEdit(f.fallback, page);
                        f.edit->setObjectName(QStringLiteral("%1_%2_%3").arg(prefix, key, f.name));
                        f.edit->setToolTip(ftip);
                        f.edit->setMaximumWidth(56);
                        row->addWidget(f.edit);
                        const QString fname = f.name;
                        QLineEdit* fe = f.edit;
                        connect(fe, &QLineEdit::returnPressed, this, [this, opt, fname, fe] { edit(opt, fname, fe->text()); });
                    }
                    it.fields.push_back(f);
                }
                closeRow();
            }
            m_items.push_back(std::move(it));
        }
        closeRow();
        v->addLayout(rows);
    }
    v->addStretch(1);
    setWidget(page);
}

CommandOptionsPanel::Item* CommandOptionsPanel::find(const QString& option)
{
    for (Item& it : m_items)
        if (it.option.compare(option, Qt::CaseInsensitive) == 0 || (it.option.isEmpty() && it.action.compare(option, Qt::CaseInsensitive) == 0)) return &it;
    return nullptr;
}
const CommandOptionsPanel::Item* CommandOptionsPanel::find(const QString& option) const { return const_cast<CommandOptionsPanel*>(this)->find(option); }

bool CommandOptionsPanel::isOff(const Item& it, const QString& value)
{
    return offWord(value) || (!it.off.isEmpty() && lowered(value) == lowered(it.off));
}

QString CommandOptionsPanel::composed(const Item& it) const
{
    QStringList parts;
    for (const Field& f : it.fields) {
        QString t = f.combo ? f.combo->currentData().toString() : f.edit ? f.edit->text().trimmed() : QString();
        if (t.isEmpty() || (!f.combo && offWord(t))) t = f.fallback;  // a choice (Yes / No) is taken as chosen
        parts << t;
    }
    return parts.join(u',');
}

void CommandOptionsPanel::send(const QString& option, const QString& value)
{
    if (m_hooks.set) m_hooks.set(option, value);
}

void CommandOptionsPanel::showOptions(const std::vector<dn::OptionState>& options, const QString& state, const QStringList& actions)
{
    m_shown = options;
    m_filling = true;
    m_state->setText(state);
    auto shown = [&](const QString& name) -> const dn::OptionState* {
        for (const dn::OptionState& o : options)
            if (QString::fromStdString(o.name).compare(name, Qt::CaseInsensitive) == 0) return &o;
        return nullptr;
    };
    for (Item& it : m_items) {
        if (it.kind == u"preset") {
            // Usable whenever the panel is (DrawCut running or not); highlighted while every option it sets that is
            // shown has its value.
            const bool usable = !options.empty();
            int matched = 0, differ = 0;
            for (const QString& w : it.set.split(u' ', Qt::SkipEmptyParts)) {
                const int eq = int(w.indexOf(u'='));
                if (eq < 0) continue;
                const dn::OptionState* o = shown(w.left(eq));
                if (!o) continue;
                const QString v = QString::fromStdString(o->value), want = w.mid(eq + 1);
                const bool same = v.compare(want, Qt::CaseInsensitive) == 0 || (offWord(v) && offWord(want));
                (same ? matched : differ)++;
            }
            QToolButton* b = it.buttons[QString()];
            b->setEnabled(usable);
            b->setChecked(usable && matched > 0 && differ == 0);
            continue;
        }
        if (it.kind == u"action") {
            bool on = actions.contains(it.action, Qt::CaseInsensitive);
            if (!on && !it.option.isEmpty()) on = shown(it.option) != nullptr;  // an option word (Rotate90)
            for (auto& [v, b] : it.buttons) b->setEnabled(on);
            continue;
        }
        const dn::OptionState* o = shown(it.option);
        const QString value = o ? QString::fromStdString(o->value) : QString();
        const bool enabled = o != nullptr;
        if (it.field) it.field->setEnabled(enabled);
        for (Field& f : it.fields) {
            if (f.edit) f.edit->setEnabled(enabled);
            if (f.combo) f.combo->setEnabled(enabled);
        }
        for (auto& [v, b] : it.buttons) b->setEnabled(enabled);
        if (!o) continue;
        if (it.kind == u"choice") {
            for (auto& [v, b] : it.buttons) b->setChecked(v.compare(value, Qt::CaseInsensitive) == 0);
        } else if (it.kind == u"toggle") {
            it.buttons[QString()]->setChecked(lowered(value) == u"yes");
        } else if (it.kind == u"flags") {
            const QStringList on = isOff(it, value) ? QStringList() : value.split(u',', Qt::SkipEmptyParts);
            for (auto& [v, b] : it.buttons) {
                bool has = false;
                for (const QString& f : on) has = has || f.trimmed().remove(u'-').remove(u'+').compare(v, Qt::CaseInsensitive) == 0;
                b->setChecked(has);
            }
        } else if (it.kind == u"number" || it.kind == u"text") {
            if (!it.field->hasFocus()) it.field->setText(value);
        } else if (it.kind == u"depth") {
            bool word = false;
            for (auto& [v, b] : it.buttons) {
                const bool is = v.compare(value, Qt::CaseInsensitive) == 0;
                b->setChecked(is);
                word = word || is;
            }
            if (!word) it.lastNumber = value;
            if (!it.field->hasFocus()) it.field->setText(word ? it.lastNumber : value);
        } else if (it.kind == u"switch") {
            const bool on = !isOff(it, value);
            it.buttons[QString()]->setChecked(on);
            if (on) {
                const QStringList parts = value.split(u',');
                for (size_t i = 0; i < it.fields.size() && int(i) < parts.size(); ++i) {
                    Field& f = it.fields[i];
                    if (f.edit && !f.edit->hasFocus()) f.edit->setText(parts[int(i)].trimmed());
                    if (f.combo) {
                        const int k = findChoice(f.combo, parts[int(i)]);
                        if (k >= 0) f.combo->setCurrentIndex(k);
                    }
                }
            }
        }
    }
    m_filling = false;
}

bool CommandOptionsPanel::click(const QString& option, const QString& value)
{
    Item* it = find(option);
    if (!it) return false;
    auto button = [&](const QString& v) -> QToolButton* {
        for (auto& [k, b] : it->buttons)
            if (k.compare(v, Qt::CaseInsensitive) == 0) return b;
        return nullptr;
    };
    QToolButton* b = button(value);
    if (!b || !b->isEnabled()) return false;
    const dn::OptionState* shownOpt = nullptr;
    for (const dn::OptionState& o : m_shown)
        if (QString::fromStdString(o.name).compare(it->option, Qt::CaseInsensitive) == 0) shownOpt = &o;
    const QString current = shownOpt ? QString::fromStdString(shownOpt->value) : QString();
    if (it->kind == u"preset") {
        if (m_hooks.preset) m_hooks.preset(it->set);
        else if (m_hooks.action) m_hooks.action(QStringLiteral("Preset ") + it->set);
        return true;
    }
    if (it->kind == u"action") {
        if (!it->option.isEmpty() && shownOpt) send(it->option, {});
        else if (m_hooks.action) m_hooks.action(it->action);
        return true;
    }
    if (it->kind == u"choice" || it->kind == u"depth") {
        QString chosen = value;
        for (auto& [k, bb] : it->buttons)
            if (bb == b) chosen = k;  // the layout's spelling
        // A choice with an "off" word (Side: None): the chosen one clicked again turns it off.
        if (it->kind == u"choice" && !it->off.isEmpty() && chosen.compare(current, Qt::CaseInsensitive) == 0) chosen = it->off;
        for (auto& [k, bb] : it->buttons) bb->setChecked(k.compare(chosen, Qt::CaseInsensitive) == 0);
        send(it->option, chosen);
        return true;
    }
    if (it->kind == u"toggle") {
        send(it->option, lowered(current) == u"yes" ? QStringLiteral("No") : QStringLiteral("Yes"));
        return true;
    }
    if (it->kind == u"switch") {
        const bool on = !isOff(*it, current);
        send(it->option, on ? (it->off.isEmpty() ? QStringLiteral("0") : it->off) : composed(*it));
        return true;
    }
    if (it->kind == u"flags") {
        QStringList on = isOff(*it, current) ? QStringList() : current.split(u',', Qt::SkipEmptyParts);
        for (QString& f : on) f = f.trimmed();
        QString flag;
        for (auto& [k, bb] : it->buttons)
            if (bb == b) flag = k;
        bool had = false;
        for (int i = on.size() - 1; i >= 0; --i)
            if (QString(on[i]).remove(u'-').remove(u'+').compare(flag, Qt::CaseInsensitive) == 0) on.removeAt(i), had = true;
        if (!had) on << flag;
        send(it->option, on.isEmpty() ? (it->off.isEmpty() ? QStringLiteral("No") : it->off) : on.join(u','));
        return true;
    }
    return false;
}

bool CommandOptionsPanel::edit(const QString& option, const QString& field, const QString& text)
{
    Item* it = find(option);
    if (!it) return false;
    if (field.isEmpty()) {
        if (!it->field || !it->field->isEnabled()) return false;
        it->field->setText(text);
        if (text.trimmed().isEmpty()) return false;
        send(it->option, text.trimmed());
        return true;
    }
    for (Field& f : it->fields) {
        if (f.name.compare(field, Qt::CaseInsensitive) != 0) continue;
        if (f.edit) {
            if (!f.edit->isEnabled()) return false;
            f.edit->setText(text);
        }
        if (f.combo) {
            if (!f.combo->isEnabled()) return false;
            const int k = findChoice(f.combo, text);
            if (k < 0) return false;
            f.combo->setCurrentIndex(k);
        }
        send(it->option, composed(*it));  // a field changed: the modifier on with it
        return true;
    }
    return false;
}

bool CommandOptionsPanel::isOn(const QString& option, const QString& value) const
{
    const Item* it = find(option);
    if (!it) return false;
    for (const auto& [k, b] : it->buttons)
        if (k.compare(value, Qt::CaseInsensitive) == 0) return b->isChecked();
    return false;
}

bool CommandOptionsPanel::isEnabled(const QString& option, const QString& value) const
{
    const Item* it = find(option);
    if (!it) return false;
    for (const auto& [k, b] : it->buttons)
        if (k.compare(value, Qt::CaseInsensitive) == 0) return b->isEnabled();
    if (it->field) return it->field->isEnabled();
    return false;
}

QString CommandOptionsPanel::fieldText(const QString& option, const QString& field) const
{
    const Item* it = find(option);
    if (!it) return {};
    if (field.isEmpty()) return it->field ? it->field->text() : QString();
    for (const Field& f : it->fields)
        if (f.name.compare(field, Qt::CaseInsensitive) == 0) return f.combo ? f.combo->currentData().toString() : f.edit ? f.edit->text() : QString();
    return {};
}

QString CommandOptionsPanel::stateText() const { return m_state ? m_state->text() : QString(); }

std::vector<CommandOptionsPanel::ButtonInfo> CommandOptionsPanel::buttons() const
{
    std::vector<ButtonInfo> out;
    for (const Item& it : m_items)
        for (const auto& [v, b] : it.buttons) {
            const QString icon = b->property("dnIcon").toString();
            out.push_back({it.option.isEmpty() ? it.action : it.option, v, icon, b->toolTip(), PlaceholderIcon::hasArtwork(icon), it.set});
        }
    return out;
}
