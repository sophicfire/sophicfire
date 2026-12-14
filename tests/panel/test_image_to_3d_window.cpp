// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card I3D (docs/commands/image_to_3d_launcher.md): the Image to 3D window. Its platforms come from
// data/image_to_3d/platforms.json (Rodin, Hunyuan3D, Tripo, Meshy, in order, https pages); each Open button hands its
// address to the opener (a recorder here: no browser), and DNURBS_OPEN_URL_LOG makes the real opener write the address
// to a file instead; a list file with a fifth platform (DNURBS_IMAGE_TO_3D_PLATFORMS) shows five rows on the next show,
// no rebuild; a broken file says so; Import generated result... hands the chosen file and the known height (0 when
// empty) to the importer and shows its line. Called from the panel tests' main (tests/test_layers_panel.cpp);
// DNURBS_PANEL_I3D=1 runs only these.
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTextStream>

#include <cstdio>
#include <cstdlib>

#include "ImageTo3DDialog.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_image_to_3d_window.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

const QStringList kUrls = {QStringLiteral("https://hyper3d.ai"), QStringLiteral("https://3d.hunyuan.tencent.com"),
                           QStringLiteral("https://www.tripo3d.ai"), QStringLiteral("https://www.meshy.ai")};
}  // namespace

void imageTo3DWindowChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    qunsetenv("DNURBS_IMAGE_TO_3D_PLATFORMS");

    // The list as shipped: four platforms in order, each with both languages' names and lines.
    QString source, error;
    const auto list = imageTo3DPlatforms(&source, &error);
    CHECK(error.isEmpty());
    CHECK(source.endsWith(QStringLiteral("data/image_to_3d/platforms.json")));
    CHECK(list.size() == 4);
    QStringList urls, ids;
    for (const auto& p : list) {
        urls << p.url;
        ids << p.id;
        CHECK(!p.name.isEmpty() && !p.nameZh.isEmpty() && !p.line.isEmpty() && !p.lineZh.isEmpty());
    }
    CHECK(urls == kUrls);
    CHECK(ids == (QStringList{QStringLiteral("rodin"), QStringLiteral("hunyuan3d"), QStringLiteral("tripo"), QStringLiteral("meshy")}));
    // The copy built into the program is the same list (a program run without its sources).
    {
        QFile a(source), b(QStringLiteral(":/image_to_3d/platforms.json"));
        // The panel tests do not build the resource in: compare only when it is there.
        if (b.exists()) CHECK(a.open(QIODevice::ReadOnly) && b.open(QIODevice::ReadOnly) && a.readAll() == b.readAll());
    }

    // Open: each button hands its address to the opener; nothing else is opened.
    QStringList opened;
    std::pair<QString, double> imported;
    ImageTo3DDialog::Hooks h;
    h.openUrl = [&](const QUrl& u) {
        opened << u.toString();
        return true;
    };
    h.import = [&](const QString& path, double height) {
        imported = {path, height};
        return QStringLiteral("72 faces, 368 x 368 x 800; turned none; scaled by 919.5; mirror plane: a clear mirror, turned -30 degrees onto x = 0.");
    };
    QString chosen = QStringLiteral("/tmp/chair generated.glb");
    h.chooseFile = [&] { return chosen; };
    auto* d = new ImageTo3DDialog(nullptr, h);
    d->show();
    QApplication::processEvents();
    CHECK(d->platformCount() == 4);
    CHECK(d->objectName() == u"ImageTo3DDialog");
    for (const QString& id : ids) {
        auto* b = d->findChild<QPushButton*>(QStringLiteral("imageTo3DOpen_") + id);
        CHECK(b != nullptr);
        if (b) b->click();
    }
    CHECK(opened == kUrls);

    // The real opener with DNURBS_OPEN_URL_LOG: the address written to the file, no browser.
    QTemporaryDir tmp;
    const QString log = tmp.filePath(QStringLiteral("opened.txt"));
    qputenv("DNURBS_OPEN_URL_LOG", log.toUtf8());
    for (const QString& u : kUrls) CHECK(imageTo3DOpenUrl(QUrl(u)));
    qunsetenv("DNURBS_OPEN_URL_LOG");
    {
        QFile f(log);
        CHECK(f.open(QIODevice::ReadOnly | QIODevice::Text));
        CHECK(QString::fromUtf8(f.readAll()).split(u'\n', Qt::SkipEmptyParts) == kUrls);
    }

    // A fifth platform added to a list file: shown the next time the window shows, without a rebuild.
    {
        QFile in(source);
        CHECK(in.open(QIODevice::ReadOnly));
        QString text = QString::fromUtf8(in.readAll());
        const int at = text.lastIndexOf(u']');
        text.insert(at, QStringLiteral(",{\"id\":\"example\",\"name\":\"Example 3D\",\"name_zh\":\"示例\",\"url\":\"https://example.com\","
                                       "\"line\":\"A test.\",\"line_zh\":\"测试。\",\"order\":5}"));
        const QString five = tmp.filePath(QStringLiteral("platforms.json"));
        QFile out(five);
        CHECK(out.open(QIODevice::WriteOnly | QIODevice::Text));
        out.write(text.toUtf8());
        out.close();
        qputenv("DNURBS_IMAGE_TO_3D_PLATFORMS", five.toUtf8());
        d->hide();
        d->show();
        QApplication::processEvents();
        CHECK(d->platformCount() == 5);
        auto* b = d->findChild<QPushButton*>(QStringLiteral("imageTo3DOpen_example"));
        CHECK(b != nullptr);
        opened.clear();
        if (b) b->click();
        CHECK(opened == QStringList{QStringLiteral("https://example.com")});
        CHECK(imageTo3DPlatforms().front().id == u"example");  // order 5: first
        // A broken file: no platforms, and why.
        QFile bad(five);
        CHECK(bad.open(QIODevice::WriteOnly | QIODevice::Truncate));
        bad.write("{ not json");
        bad.close();
        QString why;
        CHECK(imageTo3DPlatforms(nullptr, &why).empty() && !why.isEmpty());
        d->reload();
        CHECK(d->platformCount() == 0);
        qunsetenv("DNURBS_IMAGE_TO_3D_PLATFORMS");
        d->reload();
        CHECK(d->platformCount() == 4);
    }

    // Import generated result...: the chosen file and the known height go to the importer, its line is shown.
    auto* height = d->findChild<QLineEdit*>(QStringLiteral("imageTo3DHeight"));
    auto* import = d->findChild<QPushButton*>(QStringLiteral("imageTo3DImport"));
    CHECK(height && import);
    if (height && import) {
        height->setText(QStringLiteral("800"));
        import->click();
        CHECK(imported.first == chosen && imported.second == 800);
        CHECK(d->result().startsWith(QStringLiteral("72 faces")));
        height->clear();
        chosen = QStringLiteral("/tmp/b.obj");
        import->click();
        CHECK(imported.first == chosen && imported.second == 0);  // empty: not scaled
        chosen.clear();  // the file window cancelled: nothing imported
        imported = {};
        import->click();
        CHECK(imported.first.isEmpty());
    }
    delete d;
}
