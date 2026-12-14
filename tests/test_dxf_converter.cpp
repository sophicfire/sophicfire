// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DWG-A (docs/commands/dwg_import.md): the DWG converter run as a program of its own. No real converter is needed or
// used: stand-in shell scripts in a temporary folder play LibreDWG's dwg2dxf and the ODA File Converter (an .app bundle),
// so the call (its arguments as a list), the time limit, the missing-converter answer and the temporary folder's removal
// are checked.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <cstdio>
#include <string>

#include "DwgConverter.h"
#include "core/Document.h"
#include "core/DwgConvert.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {

QString minimalDxf() { return QStringLiteral(DNURBS_SOURCE_DIR "/tests/data/dxf/minimal.dxf"); }

// A shell script made executable.
bool script(const QString& path, const QString& body)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(("#!/bin/sh\n" + body).toUtf8());
    f.close();
    return f.setPermissions(f.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeUser);
}

QString readAll(const QString& path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QString makeDwg(const QDir& dir, const QString& name)
{
    const QString p = dir.filePath(name);
    QFile f(p);
    f.open(QIODevice::WriteOnly);
    f.write("AC1032 stand-in");
    return p;
}

}  // namespace

TEST(dxf_converter_libredwg_call_and_cleanup)
{
    QTemporaryDir t;
    CHECK(t.isValid());
    const QDir dir(t.path());
    const QString bin = dir.filePath(QStringLiteral("bin"));
    const QString argsFile = dir.filePath(QStringLiteral("args.txt"));
    // dwg2dxf -y -o OUT IN: writes a known DXF to OUT and keeps its arguments, one a line.
    CHECK(script(bin + QStringLiteral("/dwg2dxf"),
                 QStringLiteral("printf '%s\\n' \"$@\" > '%1'\nout=\"\"\nwhile [ $# -gt 0 ]; do case \"$1\" in -o) out=\"$2\"; shift 2;; "
                                "*) shift;; esac; done\ncp '%2' \"$out\"\n")
                     .arg(argsFile, minimalDxf())));
    dn::dwg::Places places;
    places.usePath = false;
    places.libreDirs = {bin};
    const auto c = dn::dwg::findConverter(places);
    CHECK(c && c->kind == dn::dwg::Converter::Kind::LibreDwg && c->name() == "LibreDWG dwg2dxf");
    if (!c) return;
    const QString dwg = makeDwg(dir, QStringLiteral("my plan é.dwg"));
    QString temp;
    std::string seen;
    const dn::DwgConversion r = dn::dwg::convert(*c, dwg, [&](const std::string& dxf) {
        seen = dxf;
        CHECK(QFileInfo(QString::fromStdString(dxf)).isFile());
    }, 20000, &temp);
    CHECK(r.ok && r.error.empty() && r.converter == "LibreDWG dwg2dxf");
    CHECK(!seen.empty() && QString::fromStdString(seen).startsWith(temp));
    CHECK(!temp.isEmpty() && !QFileInfo::exists(temp));  // the temporary folder is gone
    // The arguments as a list: -y, -o, the DXF in the temporary folder, the DWG (its spaces and accent one argument).
    const QStringList args = readAll(argsFile).split(u'\n', Qt::SkipEmptyParts);
    CHECK(args.size() == 4);
    if (args.size() == 4) {
        CHECK(args[0] == u"-y" && args[1] == u"-o" && args[2].startsWith(temp) && args[2].endsWith(u".dxf"));
        // (macOS hands a program its arguments' accents decomposed: compared as the same text.)
        CHECK(args[3].normalized(QString::NormalizationForm_C) == QFileInfo(dwg).absoluteFilePath().normalized(QString::NormalizationForm_C));
    }
}

TEST(dxf_converter_oda_app_and_setting)
{
    QTemporaryDir t;
    const QDir dir(t.path());
    const QString argsFile = dir.filePath(QStringLiteral("oda_args.txt"));
    // An .app with its program: IN OUT VERSION TYPE RECURSE AUDIT FILTER; each .dwg in IN becomes OUT/<name>.dxf.
    const QString app = dir.filePath(QStringLiteral("Apps/ODAFileConverter.app"));
    CHECK(script(app + QStringLiteral("/Contents/MacOS/ODAFileConverter"),
                 QStringLiteral("printf '%s\\n' \"$@\" > '%1'\nfor f in \"$1\"/*.dwg; do b=$(basename \"$f\" .dwg); cp '%2' \"$2/$b.dxf\"; done\n")
                     .arg(argsFile, minimalDxf())));
    // dwg2dxf there too: ODA is taken first.
    CHECK(script(dir.filePath(QStringLiteral("bin/dwg2dxf")), QStringLiteral("exit 1\n")));
    dn::dwg::Places places;
    places.usePath = false;
    places.libreDirs = {dir.filePath(QStringLiteral("bin"))};
    places.odaApps = {app};
    auto c = dn::dwg::findConverter(places);
    CHECK(c && c->kind == dn::dwg::Converter::Kind::Oda && c->program.endsWith(u"Contents/MacOS/ODAFileConverter"));
    // Set in Settings (the .app or its program): found there without /Applications.
    places.odaApps.clear();
    places.odaSetting = app;
    c = dn::dwg::findConverter(places);
    CHECK(c && c->kind == dn::dwg::Converter::Kind::Oda);
    // Not set and not installed: ODA is not looked for anywhere else; dwg2dxf is.
    places.odaSetting.clear();
    c = dn::dwg::findConverter(places);
    CHECK(c && c->kind == dn::dwg::Converter::Kind::LibreDwg);
    places.odaSetting = app;
    c = dn::dwg::findConverter(places);
    if (!c) return;
    QString temp;
    bool used = false;
    const dn::DwgConversion r = dn::dwg::convert(*c, makeDwg(dir, QStringLiteral("site.dwg")),
                                                 [&](const std::string&) { used = true; }, 20000, &temp);
    CHECK(r.ok && used && r.converter == "ODA File Converter");
    CHECK(!QFileInfo::exists(temp));
    const QStringList args = readAll(argsFile).split(u'\n', Qt::SkipEmptyParts);
    CHECK(args.size() == 7);
    if (args.size() == 7) {
        CHECK(args[0].startsWith(temp) && args[1].startsWith(temp) && args[0] != args[1]);
        CHECK(args[2] == u"ACAD2018" && args[3] == u"DXF" && args[4] == u"0" && args[5] == u"1" && args[6] == u"*.DWG");
    }
}

TEST(dxf_converter_time_limit_failure_missing)
{
    QTemporaryDir t;
    const QDir dir(t.path());
    // One that takes too long: stopped at the limit, the folder removed.
    CHECK(script(dir.filePath(QStringLiteral("slow/dwg2dxf")), QStringLiteral("exec sleep 30\n")));
    dn::dwg::Places places;
    places.usePath = false;
    places.libreDirs = {dir.filePath(QStringLiteral("slow"))};
    auto c = dn::dwg::findConverter(places);
    CHECK(c.has_value());
    const QString dwg = makeDwg(dir, QStringLiteral("a.dwg"));
    if (c) {
        QString temp;
        bool used = false;
        const dn::DwgConversion r = dn::dwg::convert(*c, dwg, [&](const std::string&) { used = true; }, 700, &temp);
        CHECK(!r.ok && !used && r.error.find("longer than 1 s") != std::string::npos);
        CHECK(r.seconds < 10);
        CHECK(!QFileInfo::exists(temp));
    }
    // One that fails: its exit code and what it said.
    CHECK(script(dir.filePath(QStringLiteral("bad/dwg2dxf")), QStringLiteral("echo 'cannot read this DWG version'\nexit 3\n")));
    places.libreDirs = {dir.filePath(QStringLiteral("bad"))};
    c = dn::dwg::findConverter(places);
    if (c) {
        const dn::DwgConversion r = dn::dwg::convert(*c, dwg, [](const std::string&) {}, 20000);
        CHECK(!r.ok && r.error.find("exit code 3") != std::string::npos && r.error.find("cannot read this DWG") != std::string::npos);
    }
    // ODA writes no DXF and leaves its reason in a file beside it, with exit code 0: the reason is told.
    const QString app = dir.filePath(QStringLiteral("Apps/ODAFileConverter.app"));
    CHECK(script(app + QStringLiteral("/Contents/MacOS/ODAFileConverter"),
                 QStringLiteral("printf 'OdError thrown during readFile of drawing \"%s\" :\n  Unexpected end of file\n\n' "
                                "\"$1/drawing.dwg\" > \"$2/drawing.dxf.err\"\n")));
    places.odaSetting = app;
    c = dn::dwg::findConverter(places);
    CHECK(c && c->kind == dn::dwg::Converter::Kind::Oda);
    if (c) {
        const dn::DwgConversion r = dn::dwg::convert(*c, dwg, [](const std::string&) {}, 20000);
        CHECK(!r.ok && r.error.find("Unexpected end of file. The file may be damaged") != std::string::npos);
        CHECK(r.error.find("OdError") == std::string::npos);
    }
    places.odaSetting.clear();
    // None installed.
    places.libreDirs = {dir.filePath(QStringLiteral("nothing here"))};
    CHECK(!dn::dwg::findConverter(places).has_value());
    // And through the core's Import as the program sets it up: no converter -> the explanation.
    dn::setDwgToDxf([places](const std::string& path, const std::function<void(const std::string&)>& use) {
        const auto found = dn::dwg::findConverter(places);
        if (!found) {
            dn::DwgConversion none;
            none.noConverter = true;
            return none;
        }
        return dn::dwg::convert(*found, QString::fromStdString(path), use, 20000);
    });
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    std::string report;
    bool none = false;
    CHECK(!dn::importDrawing(doc, dwg.toStdString(), {}, ids, report, &none));
    CHECK(none && report.find("ODA File Converter") != std::string::npos);
    dn::setDwgToDxf(nullptr);
}

TEST(dxf_converter_open_through_hook)
{
    QTemporaryDir t;
    const QDir dir(t.path());
    CHECK(script(dir.filePath(QStringLiteral("bin/dwg2dxf")),
                 QStringLiteral("while [ $# -gt 0 ]; do case \"$1\" in -o) out=\"$2\"; shift 2;; *) shift;; esac; done\n"
                                "cp '%1' \"$out\"\n").arg(minimalDxf())));
    dn::dwg::Places places;
    places.usePath = false;
    places.libreDirs = {dir.filePath(QStringLiteral("bin"))};
    dn::setDwgToDxf([places](const std::string& path, const std::function<void(const std::string&)>& use) {
        return dn::dwg::convert(*dn::dwg::findConverter(places), QString::fromStdString(path), use, 20000);
    });
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    std::string report;
    dn::DxfOptions open;
    open.open = true;
    CHECK(dn::importDrawing(doc, makeDwg(dir, QStringLiteral("house.dwg")).toStdString(), open, ids, report));
    CHECK(ids.size() == 1 && report.find("Read house.dwg") != std::string::npos &&
          report.find("Converted from DWG by the LibreDWG dwg2dxf in") != std::string::npos);
    dn::setDwgToDxf(nullptr);
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    dn::initOpenNurbs();
    const std::string only = argc > 1 ? argv[1] : "";
    for (auto& [name, fn] : testing::tests()) {
        if (!only.empty() && name.find(only) == std::string::npos) continue;
        const int before = testing::failed;
        fn();
        std::printf("%s %s\n", testing::failed == before ? "PASS" : "FAIL", name.c_str());
    }
    std::printf("%d checks, %d failed\n", testing::checks, testing::failed);
    return testing::failed ? 1 : 0;
}
