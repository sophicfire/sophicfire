// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card DCUT-3 (docs/commands/draw_cut.md, "DCUT-3"): a command's own panel in the right panel column, made from the
// command's options. What the panel holds and the icons it shows come from a small layout (data/command_panels/
// <Command>.json, compiled in); the values come from the options the command's prompt lists (name, value, kind, choices),
// so the panel and the command line always show the same: a value typed on the command line shows here at once, a click
// here is sent as Name=Value (the window types it, or keeps it as the next run's default, or changes the selected
// object, as the command's hooks decide). An option the prompt does not list just now is greyed.
//
// Item kinds of the layout:
//   choice   one icon button per value; the current one highlighted. Click: Name=Value.
//   toggle   one icon button for a Yes/No option. Click: Name=Yes|No.
//   number / text   a value field. Enter: Name=<text>.
//   depth    a number field and buttons for words (Through, ToFace). Click: Name=Word; Enter: Name=<number>.
//   switch   an icon button that turns a modifier on or off, with its value fields (Array: count, spacing, axis). On:
//            Name=<fields joined by commas>, off: Name=<"off">; a field changed: sent at once (turns it on).
//   flags    one icon button per flag of a list option (Mirror X, Y, Z). Name=X,Z or Name=<"off">.
//   action   a button that is not an option (Apply, Cancel, Repeat, Rotate90 ...): the hook decides.
//   preset   (card DCUT-4) one button setting several options at once: its "set" (Name=Value words) goes to the preset
//            hook (else to the action hook as "Preset <words>"); highlighted while the options it sets have those values.
// Only DrawCut uses it so far; another command opts in with a layout file of its own.

#include <functional>
#include <map>
#include <vector>

#include <QJsonObject>
#include <QScrollArea>
#include <QString>
#include <QStringList>

#include "core/Command.h"

class QLabel;
class QLineEdit;
class QToolButton;
class QComboBox;

class CommandOptionsPanel : public QScrollArea {
public:
    struct Hooks {
        // An option's new value (a word without a value, Rotate90: `value` empty).
        std::function<void(const QString& option, const QString& value)> set;
        // An action button (its "action" in the layout).
        std::function<void(const QString& action)> action;
        // A preset button (card DCUT-4): its Name=Value words, space-separated.
        std::function<void(const QString& words)> preset;
    };
    CommandOptionsPanel(const QJsonObject& layout, Hooks hooks, QWidget* parent = nullptr);
    // The layout compiled in for a command (:/command_panels/<command>.json); empty when it has none.
    static QJsonObject layoutFor(const QString& command);

    QString command() const { return m_command; }
    // The values shown, as the prompt lists them (options not there greyed), and a line saying what a click does now.
    // `actions`: the action buttons that can be used now (others greyed).
    void showOptions(const std::vector<dn::OptionState>& options, const QString& state, const QStringList& actions);

    // ---- tests and the control channel
    // A button clicked: a choice's or flag's value, a toggle or switch (value empty), an action (option = its action).
    bool click(const QString& option, const QString& value = {});
    // A field edited and Enter pressed: `field` the switch's field name, or empty for the option's own field.
    bool edit(const QString& option, const QString& field, const QString& text);
    // Whether that button is highlighted (checked) / usable.
    bool isOn(const QString& option, const QString& value = {}) const;
    bool isEnabled(const QString& option, const QString& value = {}) const;
    QString fieldText(const QString& option, const QString& field = {}) const;
    QString stateText() const;
    // Every button's tooltip and whether its icon is drawn (not a placeholder), for the tests.
    struct ButtonInfo {
        QString option, value, icon, tip;
        bool hasArt = false;
        QString set;  // a preset's words
    };
    std::vector<ButtonInfo> buttons() const;

private:
    struct Field {
        QString name;
        QLineEdit* edit = nullptr;
        QComboBox* combo = nullptr;
        QString fallback;
    };
    struct Item {
        QString option, kind, off, action;
        QString set;  // preset: the Name=Value words it sets
        std::map<QString, QToolButton*> buttons;  // by value ("" for a toggle, switch or action)
        QLineEdit* field = nullptr;               // number, text, depth
        std::vector<Field> fields;                // switch
        QString lastNumber;                       // depth: the number shown when a word is chosen
    };
    void build(const QJsonObject& layout);
    QToolButton* makeButton(QWidget* parent, const QString& icon, const QString& tip, const QString& name);
    void send(const QString& option, const QString& value);
    QString composed(const Item& it) const;  // a switch's fields as its value
    Item* find(const QString& option);
    const Item* find(const QString& option) const;
    static bool isOff(const Item& it, const QString& value);

    Hooks m_hooks;
    QString m_command;
    QLabel* m_state = nullptr;
    std::vector<Item> m_items;
    std::vector<dn::OptionState> m_shown;
    bool m_filling = false;
};
