// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card PROV (docs/legal/provenance.md): Help > About Sophicfire opens with every field: name, version, build id,
// copyright, licence with its full text, trademark note, and the third-party licences. Called from the panel tests' main
// (tests/test_layers_panel.cpp); DNURBS_PANEL_PROV=1 runs it alone, DNURBS_PROV_SHOT=<file.png> saves a picture of it.
#include <QApplication>
#include <QLabel>
#include <QScrollBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <cstdio>
#include <cstdlib>

#include "AboutDialog.h"
#include "core/Provenance.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_about_prov.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void aboutProvChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    AboutDialog d;
    d.show();
    QApplication::processEvents();
    CHECK(d.isVisible() && d.objectName() == u"aboutSophicfire");
    CHECK(d.line(QStringLiteral("name")) == u"Sophicfire");
    CHECK(d.line(QStringLiteral("version")).contains(QStringLiteral(DNURBS_APP_VERSION)));  // card RELEASE
    const QString build = QString::fromUtf8(dn::provenance::buildId());
    CHECK(!build.isEmpty() && d.line(QStringLiteral("build")).contains(build));
    CHECK(d.line(QStringLiteral("copyright")) == u"Copyright (c) 2026 Wendong Wang");
    const QString licence = d.line(QStringLiteral("licence"));
    CHECK(licence.contains(QStringLiteral("MPL-2.0")) && licence.contains(QStringLiteral("https://mozilla.org/MPL/2.0/")) &&
          licence.contains(QStringLiteral("#licence")));
    const QString tm = d.line(QStringLiteral("trademark"));
    CHECK(tm.contains(QStringLiteral("Wendong Wang")) && tm.contains(QStringLiteral("2.3")));
    // The app icon drawn.
    const auto* icon = d.findChild<QLabel*>(QStringLiteral("about.icon"));
    CHECK(icon && !icon->pixmap().isNull());
    // Third-party licences: NOTICE's list and the licence files in full, in a page that scrolls.
    const QString third = d.thirdParty()->toPlainText();
    for (const char* part : {"openNURBS", "Robert McNeel", "zlib", "Jean-loup Gailly", "Qt 6", "LGPL", "Open CASCADE", "oneTBB",
                             "Apache", "Noto Sans SC", "IBM Plex Mono", "SIL OPEN FONT LICENSE", "trademarks of Wendong Wang"})
        CHECK(third.contains(QString::fromLatin1(part)));
    CHECK(d.thirdParty()->verticalScrollBar()->maximum() > 0);
    // The licence's full text behind the link.
    d.showLicence();
    QApplication::processEvents();
    auto* tabs = d.findChild<QTabWidget*>(QStringLiteral("about.tabs"));
    CHECK(tabs && tabs->currentWidget() == d.licenceText());
    CHECK(d.licenceText()->toPlainText().startsWith(QStringLiteral("Mozilla Public License Version 2.0")));
    if (const char* shot = std::getenv("DNURBS_PROV_SHOT"); shot && *shot) {
        if (tabs) tabs->setCurrentIndex(0);
        QApplication::processEvents();
        d.grab().save(QString::fromLocal8Bit(shot));
    }
    d.close();
}
