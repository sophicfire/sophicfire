// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card DWG-A (docs/commands/dwg_import.md): finding and running the DWG converter the user installed (the ODA File
// Converter, or LibreDWG's dwg2dxf) as a program of its own: QProcess with its arguments as a list (no shell), a time
// limit, into a fresh temporary folder removed afterwards. Sophicfire bundles, downloads and installs neither.

#include <QString>
#include <QStringList>
#include <functional>
#include <optional>
#include <string>

#include "core/DwgConvert.h"

namespace dn::dwg {

// Where to look.
struct Places {
    QString odaSetting;      // Settings > Files > ODA File Converter (an .app or its program); empty: not set
    QStringList odaApps;     // .app bundles to look for (in /Applications)
    QStringList libreDirs;   // folders to look for dwg2dxf in, after the PATH
    bool usePath = true;     // look on the PATH for dwg2dxf too
};
// The places Sophicfire looks in: the setting, /Applications/ODAFileConverter*.app, then dwg2dxf on the PATH,
// /opt/homebrew/bin and /usr/local/bin.
Places defaultPlaces();

struct Converter {
    enum class Kind { Oda, LibreDwg } kind = Kind::Oda;
    QString program;  // the program run
    std::string name() const { return kind == Kind::Oda ? "ODA File Converter" : "LibreDWG dwg2dxf"; }
};
// The first converter found: the ODA File Converter where the setting says, then in /Applications, then dwg2dxf.
std::optional<Converter> findConverter(const Places& places);

// Converts `dwg` with `c` within `timeoutMs`, calls `use` with the DXF while the temporary folder holds it, then removes
// the folder. `tempFolder` (when given) gets the folder's path (tests check it is gone).
DwgConversion convert(const Converter& c, const QString& dwg, const std::function<void(const std::string&)>& use,
                      int timeoutMs, QString* tempFolder = nullptr);

// Sets the core's hook (dn::setDwgToDxf) to find the converter in the default places each time and run it (3 minutes at
// most). Called once at start.
void install();
// Whether a converter is installed now (the window asks before opening a DWG, to show its dialog).
bool available();

}  // namespace dn::dwg
