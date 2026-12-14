// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card I3D (docs/commands/image_to_3d_launcher.md): the ImageTo3D command and the Image to 3D window (ImageTo3DDialog.h).
//   ImageTo3D                              the window (one: shown again and raised when it is open)
//   ImageTo3D List                         the platforms and their addresses
//   ImageTo3D Import=<path> [Height=800]   what the window's Import generated result... does: the existing Import with
//                                          Orient=Yes, AsReference=Yes and Layer="Image to 3D" (core/ImageTo3D.h)
// No platform's API is called, no picture is uploaded, no key is kept: the platforms are opened in the system browser.
#include <QRegularExpression>
#include <set>

#include "ImageTo3DDialog.h"
#include "Language.h"
#include "MainWindow.h"
#include "core/ImageTo3D.h"

bool MainWindow::runImageTo3DCommand(const QString& text)
{
    const QString t = text.trimmed();
    const QString name = t.section(u' ', 0, 0);
    if (name.compare(QStringLiteral("ImageTo3D"), Qt::CaseInsensitive) != 0) return false;
    QString rest = t.mid(name.size()).trimmed();
    if (rest.isEmpty()) {
        showImageTo3D();
        return true;
    }
    if (rest.compare(QStringLiteral("List"), Qt::CaseInsensitive) == 0 || rest.compare(QStringLiteral("List=Yes"), Qt::CaseInsensitive) == 0) {
        QString error;
        const auto list = imageTo3DPlatforms(nullptr, &error);
        if (!error.isEmpty()) say(error);
        say(qtr("ImageTo3D: %1 platforms, each opened in the browser from the Image to 3D window:", int(list.size())));
        for (const ImageTo3DPlatform& p : list) say(QStringLiteral("  %1  %2").arg(p.name, p.url));
        return true;
    }
    double height = 0;
    static const QRegularExpression kHeight(QStringLiteral("(^|\\s)Height=([0-9.]+)"), QRegularExpression::CaseInsensitiveOption);
    if (const auto m = kHeight.match(rest); m.hasMatch()) {
        height = m.captured(2).toDouble();
        rest.remove(m.capturedStart(0), m.capturedLength(0));
        rest = rest.trimmed();
    }
    static const QRegularExpression kImport(QStringLiteral("^Import=(.+)$"), QRegularExpression::CaseInsensitiveOption);
    const auto m = kImport.match(rest);
    if (!m.hasMatch()) {
        say(qtr("ImageTo3D: alone it opens the Image to 3D window; ImageTo3D List names the platforms; ImageTo3D Import=<file> "
                "[Height=<number>] brings a generated mesh in as a reference."));
        return true;
    }
    QString path = m.captured(1).trimmed();
    if (path.size() > 1 && path.startsWith(u'"') && path.endsWith(u'"')) path = path.mid(1, path.size() - 2);
    if (!headless()) showImageTo3D();
    const QString line = importImageTo3D(path, height);
    if (m_imageTo3D) m_imageTo3D->setResult(line);
    return true;
}

void MainWindow::showImageTo3D()
{
    if (!m_imageTo3D) {
        ImageTo3DDialog::Hooks h;
        h.import = [this](const QString& path, double height) { return importImageTo3D(path, height); };
        m_imageTo3D = new ImageTo3DDialog(this, h);
    }
    m_imageTo3D->show();
    m_imageTo3D->raise();
    m_imageTo3D->activateWindow();
}

QString MainWindow::importImageTo3D(const QString& path, double height)
{
    if (m_runner.active()) m_runner.input(dn::Input::escape());  // a command waiting is cancelled first, as a click on a menu does
    std::set<dn::ObjectId> before;
    for (const dn::Object& o : m_doc.objects()) before.insert(o.id);
    QStringList said;
    m_sayCapture = &said;
    m_runner.start("Import", dn::imageTo3DImportArgs(path.toStdString(), height));
    m_sayCapture = nullptr;
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    std::vector<dn::ObjectId> ids;
    for (const dn::Object& o : m_doc.objects())
        if (!before.count(o.id)) ids.push_back(o.id);
    const QString report = said.join(u' ');
    if (ids.empty()) return qtr("Not imported: %1", report.isEmpty() ? qtr("nothing was read from %1.", path) : report);
    const dn::ImageTo3DResult r = dn::imageTo3DResult(m_doc, ids, report.toStdString());
    // ReferenceOrient's three words for how well it is mirrored.
    const QString quality = r.mirror == "a clear mirror"        ? qtr("a clear mirror")
                            : r.mirror == "roughly mirrored"    ? qtr("roughly mirrored")
                            : r.mirror == "not mirrored well"   ? qtr("not mirrored well")
                                                                : QString::fromStdString(r.mirror);
    const QString mirror = r.mirror.empty() ? qtr("none found")
                           : r.mirrorAligned ? qtr("%1, turned %2 degrees onto x = 0", quality, r.mirrorTurn)
                                             : qtr("%1, left as it was", quality);
    const QString line =
        qtr("Imported as a reference on the layer \"Image to 3D\": %1 faces, %2 x %3 x %4; turned %5; %6; mirror plane: %7. "
            "One Undo takes it back.",
            QString::number(r.faces), QString::number(r.sx, 'g', 4), QString::number(r.sy, 'g', 4), QString::number(r.sz, 'g', 4),
            r.turned.empty() ? qtr("none") : QString::fromStdString(r.turned),
            r.scale > 0 ? qtr("scaled by %1", QString::number(r.scale, 'g', 4)) : qtr("not scaled"), mirror);
    say(QStringLiteral("ImageTo3D: ") + line);
    return line;
}
