// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DWG-A (docs/commands/dwg_import.md): the user's DWG converter, run as a separate program.
#include "DwgConverter.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cstdio>

#include "ProgramOptions.h"

namespace dn::dwg {

namespace {

bool runnable(const QString& path)
{
    const QFileInfo f(path);
    return f.isFile() && f.isExecutable();
}

// An .app bundle's program (Contents/MacOS/ODAFileConverter, else the first program there); a program as it is.
QString odaProgram(const QString& path)
{
    if (path.isEmpty()) return {};
    const QFileInfo f(path);
    if (f.isDir()) {
#ifdef Q_OS_WIN
        const QString exe = QDir(path).filePath(QStringLiteral("ODAFileConverter.exe"));
        return runnable(exe) ? exe : QString();
#endif
        const QDir macos(QDir(path).filePath(QStringLiteral("Contents/MacOS")));
        const QString named = macos.filePath(QStringLiteral("ODAFileConverter"));
        if (runnable(named)) return named;
        for (const QFileInfo& e : macos.entryInfoList(QDir::Files | QDir::Executable, QDir::Name))
            if (e.isExecutable()) return e.absoluteFilePath();
        return {};
    }
    return runnable(path) ? f.absoluteFilePath() : QString();
}

QStringList toQt(const std::vector<std::string>& v)
{
    QStringList out;
    for (const auto& s : v) out << QString::fromStdString(s);
    return out;
}

}  // namespace

Places defaultPlaces()
{
    Places p;
    p.odaSetting = dn::options::odaConverterPath();
#ifdef Q_OS_WIN  // C:/Program Files/ODA/ODAFileConverter <version>/ODAFileConverter.exe
    const QDir oda(qEnvironmentVariable("ProgramFiles", QStringLiteral("C:/Program Files")) + QStringLiteral("/ODA"));
    for (const QString& name : oda.entryList({QStringLiteral("ODAFileConverter*")}, QDir::Dirs, QDir::Name | QDir::Reversed))
        p.odaApps << oda.filePath(name);
    return p;
#endif
    const QDir apps(QStringLiteral("/Applications"));
    for (const QString& name : apps.entryList({QStringLiteral("ODAFileConverter*.app")}, QDir::Dirs, QDir::Name))
        p.odaApps << apps.filePath(name);
    p.libreDirs = {QStringLiteral("/opt/homebrew/bin"), QStringLiteral("/usr/local/bin")};
    return p;
}

std::optional<Converter> findConverter(const Places& places)
{
    // ODA only where the user put it (the setting) or installed it (/Applications): its use is the user's, under its terms.
    if (const QString prog = odaProgram(places.odaSetting); !prog.isEmpty()) return Converter{Converter::Kind::Oda, prog};
    for (const QString& app : places.odaApps)
        if (const QString prog = odaProgram(app); !prog.isEmpty()) return Converter{Converter::Kind::Oda, prog};
    const QString name = QStringLiteral("dwg2dxf");
    if (places.usePath)
        if (const QString found = QStandardPaths::findExecutable(name); !found.isEmpty())
            return Converter{Converter::Kind::LibreDwg, found};
    if (!places.libreDirs.isEmpty())
        if (const QString found = QStandardPaths::findExecutable(name, places.libreDirs); !found.isEmpty())
            return Converter{Converter::Kind::LibreDwg, found};
    return std::nullopt;
}

DwgConversion convert(const Converter& c, const QString& dwg, const std::function<void(const std::string&)>& use,
                      int timeoutMs, QString* tempFolder)
{
    DwgConversion r;
    r.converter = c.name();
    r.program = c.program.toStdString();
    QElapsedTimer clock;
    clock.start();
    const QFileInfo in(dwg);
    if (!in.isFile()) {
        r.error = "there is no file " + dwg.toStdString() + ".";
        return r;
    }
    QTemporaryDir tmp(QDir::temp().filePath(QStringLiteral("sophicfire-dwg-XXXXXX")));  // removed when it goes
    if (!tmp.isValid()) {
        r.error = "could not make a temporary folder.";
        return r;
    }
    if (tempFolder) *tempFolder = tmp.path();
    const QDir dir(tmp.path());
    dir.mkpath(QStringLiteral("in"));
    dir.mkpath(QStringLiteral("out"));
    const QString outDir = dir.filePath(QStringLiteral("out"));
    // A plain name for the copy (the converter is spared spaces and accents; the title keeps the file's own name).
    const QString base = QStringLiteral("drawing");
    QStringList args;
    if (c.kind == Converter::Kind::Oda) {
        // ODA converts a folder: the DWG alone in one.
        const QString inDir = dir.filePath(QStringLiteral("in"));
        if (!QFile::copy(dwg, QDir(inDir).filePath(base + QStringLiteral(".dwg")))) {
            r.error = "could not copy the file into a temporary folder.";
            return r;
        }
        args = toQt(odaArguments(QDir::toNativeSeparators(inDir).toStdString(), QDir::toNativeSeparators(outDir).toStdString()));
    } else {
        args = toQt(dwg2dxfArguments(in.absoluteFilePath().toStdString(),
                                     QDir(outDir).filePath(base + QStringLiteral(".dxf")).toStdString()));
    }
    QProcess p;
    p.setProgram(c.program);
    p.setArguments(args);
    p.setWorkingDirectory(tmp.path());
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start();
    if (!p.waitForStarted(10000)) {
        r.error = "the " + r.converter + " (" + r.program + ") could not be started: " + p.errorString().toStdString() + ".";
        return r;
    }
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        p.waitForFinished(3000);
        char buf[160];
        std::snprintf(buf, sizeof buf, "it took longer than %d s and was stopped.", (timeoutMs + 999) / 1000);
        r.error = buf;
        r.seconds = double(clock.elapsed()) / 1000.0;
        return r;
    }
    const QString output = QString::fromLocal8Bit(p.readAll()).trimmed();
    // The DXF: ours by name, else whichever .dxf it wrote.
    QString dxf = QDir(outDir).filePath(base + QStringLiteral(".dxf"));
    if (!QFileInfo(dxf).isFile()) {
        const QStringList made = QDir(outDir).entryList({QStringLiteral("*.dxf"), QStringLiteral("*.DXF")}, QDir::Files);
        dxf = made.isEmpty() ? QString() : QDir(outDir).filePath(made.front());
    }
    r.seconds = double(clock.elapsed()) / 1000.0;
    if (dxf.isEmpty()) {
        QString why = p.exitStatus() == QProcess::CrashExit ? QStringLiteral("it stopped unexpectedly")
                                                            : QStringLiteral("it wrote no DXF (exit code %1)").arg(p.exitCode());
        if (!output.isEmpty()) why += QStringLiteral(": ") + output.right(300);
        // The ODA File Converter leaves what went wrong beside where the DXF would be (drawing.dxf.err): its last line.
        QFile said(QDir(outDir).filePath(base + QStringLiteral(".dxf.err")));
        if (said.open(QIODevice::ReadOnly)) {
            QString last = QString::fromUtf8(said.read(1 << 16)).trimmed().section(u'\n', -1).trimmed();
            while (last.endsWith(u'.')) last.chop(1);
            if (!last.isEmpty() && !last.contains(tmp.path())) why += QStringLiteral(": ") + last.left(300);
            why += QStringLiteral(". The file may be damaged, or not a DWG");
        }
        r.error = why.toStdString() + ".";
        return r;
    }
    use(dxf.toStdString());
    r.ok = true;
    return r;  // the temporary folder goes with `tmp`
}

void install()
{
    dn::setDwgToDxf([](const std::string& dwg, const std::function<void(const std::string&)>& use) {
        const auto c = findConverter(defaultPlaces());
        if (!c) {
            DwgConversion none;
            none.noConverter = true;
            return none;
        }
        return convert(*c, QString::fromStdString(dwg), use, 180000);
    });
}

bool available() { return findConverter(defaultPlaces()).has_value(); }

}  // namespace dn::dwg
