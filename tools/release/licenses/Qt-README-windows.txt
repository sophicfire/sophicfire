Qt in Sophicfire for Windows

Sophicfire uses the Qt framework (https://www.qt.io) under the GNU Lesser General Public License version 3
(LGPL-3.0.txt here; it refers to the GNU General Public License version 3, GPL-3.0.txt here). Sophicfire itself is
under the Mozilla Public License 2.0; only Qt modules available under the LGPL are used (Core, Gui, Widgets, Svg,
OpenGL, OpenGLWidgets, Network, PrintSupport, Qml), and none of Qt's GPL-only modules or tools.

Where Qt is: the Qt6*.dll files beside Sophicfire.exe, its plug-ins in the folders there (platforms, imageformats,
styles ...), its own Chinese translations in translations. They are The Qt Company's builds, unmodified.

Qt's source code: the version given at the end of this file, from https://download.qt.io/official_releases/qt/
(or https://code.qt.io/cgit/qt/). On request we will also send you a copy of the exact Qt sources used, for at least
three years from this release; ask through the project's GitHub page.

Using your own Qt: the Qt libraries are separate files that the program loads when it starts, so you can replace them
with your own build of the same Qt version (binary compatible). Sophicfire's own source code is public under the MPL
2.0 as well, so you can also rebuild the whole program against your Qt.
