Qt in Sophicfire.app

Sophicfire uses the Qt framework (https://www.qt.io) under the GNU Lesser General Public License version 3
(LGPL-3.0.txt here; it refers to the GNU General Public License version 3, GPL-3.0.txt here). Sophicfire itself is
under the Mozilla Public License 2.0; only Qt modules available under the LGPL are used (Core, Gui, Widgets, Svg,
OpenGL, OpenGLWidgets, Network, PrintSupport, Qml), and none of Qt's GPL-only modules or tools.

Where Qt is:
  Contents/Frameworks/Qt*.framework   the Qt libraries, dynamically linked, unmodified
  Contents/PlugIns/                   Qt's plug-ins (platform, image formats, styles, icon engines, TLS ...)
  Contents/Resources/translations/    Qt's own Chinese translations

Qt's source code: the version given at the end of this file, from https://download.qt.io/official_releases/qt/
(or https://code.qt.io/cgit/qt/). The libraries in this app were built from those sources by Homebrew
(https://github.com/Homebrew/homebrew-core, formulae qtbase, qtsvg, qtdeclarative) without changes. On request we
will also send you a copy of the exact Qt sources used, for at least three years from this release; ask through the
project's GitHub page.

Using your own Qt: the Qt libraries are separate files that the program loads when it starts, so you can replace them
with your own build of the same Qt version (binary compatible). Copy your frameworks over the ones in
Contents/Frameworks, then sign the app again, ad hoc if you like (codesign --force --deep --sign - Sophicfire.app),
because replacing a file breaks the developer's signature. Sophicfire's own source code is public under the MPL 2.0
as well, so you can also rebuild the whole program against your Qt.
