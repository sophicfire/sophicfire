// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// WhereIs (docs/commands/where_is.md): every place a command can be clicked in the interface, read from the
// registry's layout: menu items, buttons on the toolbar tabs and the left toolbar, and buttons inside their flyouts
// (and flyouts inside those), left or right click.

#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

class Registry;

struct WherePlace {
    enum class Kind { Menu, Button };
    Kind kind = Kind::Button;
    QString actionId;  // the action found there (the command, or one way of running it)

    // Menu: the menus from the menu bar down to the one holding the item, and the item's text.
    QStringList menus;
    QString item;

    // Button: where the way in starts (a toolbar tab along the top, or a tab of the left toolbar), then each button on
    // the way: (toolbar, index of the button in it); every one but the last is opened by its corner (its flyout).
    enum class Root { Tab, Side };
    Root root = Root::Tab;
    int rootIndex = -1;
    QVector<QPair<QString, int>> steps;
    bool right = false;  // the command is the button's right click

    QString text;   // the whole way in words: "Menu: Analyze > Mass Properties > Area Centroid"
    QString brief;  // a short form for the command line's list: "Analyze ▸ Mass Properties"
};

// The places of the command with this id: menu items first (in menu bar order), then buttons, those needing fewest
// flyouts first. Each toolbar is reached the shortest way only.
QVector<WherePlace> wherePlaces(const Registry& reg, const QString& commandId);
