// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The interface's language (docs/commands/languages.md): which one, and the window's text in it.
//
// Every text the window shows is written in English and wrapped: `qtr("Layers")`, `qtr("%1 objects", n)`. One table
// (context "DNURBS") holds the translations: translations/dnurbs_zh_CN.ts compiled in, and the registry's names of
// menus, buttons and tabs (registry/i18n/zh_CN.json, made by tools/registry/build_registry.py). A text without a
// translation shows in English. The core's dn::tr reads the same table.

#include <QHash>
#include <QString>

class QApplication;

namespace dn {

// "en" or "zh_CN".
QString currentLanguage();          // the language this run uses
QString chosenLanguage();           // the language the next start will use (Settings, Language)
void chooseLanguage(const QString& code);
QString languageName(const QString& code);  // "English", "中文": each in its own language

// Picks the language (`forced`: --language; else the setting; else the system's: Chinese if the Mac's first language is
// Chinese, English otherwise) and installs its translations. Call once, after the QApplication is made.
void installLanguage(const QString& forced = {});

// The registry's names in the current language (English name -> translation), added to the table.
void addTranslations(const QHash<QString, QString>& table);

// A text with the Mac's key signs (⌘ ⌥ ⇧, Cmd+) as this system names those keys; on the Mac as it is. qtr does it.
QString platformKeys(QString text);

}  // namespace dn

// An English text in the interface's language.
QString qtr(const char* source);
// A text not written here (a registry label, a name from the core), looked up the same way.
QString qtr(const QString& source);

// The same English meaning something else here ("Open": not closed, not a file to open): `disambiguation` tells the two
// apart in the table.
QString qtrAs(const char* disambiguation, const char* source);

// A toolbar tab's label (card 58A): looked up as "toolbar tab" first, so a tab can read otherwise than the same English
// word elsewhere (the Cut tab is 切削, the clipboard's Cut 剪切); a label without such an entry reads as qtr gives it.
QString qtrTab(const QString& label);
// A menu's or menu item's label (card 77G): looked up as "menu" first, so the Window menu reads 窗口 while the window
// option of a building (Window=) keeps 窗型, and Window > Panels 面板 while a panel pattern keeps 嵌板.
QString qtrMenu(const QString& label);
// Card 77G: lines the core and the code engine write in a fixed English form, because MCP and the tools read them back
// ("Command: Box", "ReadCommandFile: stopped at line 3 (...): ...", "1 object selected.", a script's "new: id 4 ...",
// "error: line 2: ..."), in the interface's language for showing only: the command history pane and the Script Editor's
// output use it; what is kept and read back (CommandHistory, the control channel) stays English. Several lines at once
// are translated line by line; a line of another form comes back as it is.
QString qtrShownLines(const QString& text);

template <class... Args>
QString qtr(const char* source, const Args&... args)
{
    QString s = qtr(source);
    ((s = s.arg(args)), ...);  // %1, %2, ... in order
    return s;
}
