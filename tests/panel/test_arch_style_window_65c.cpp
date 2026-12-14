// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65C (docs/commands/batch65_arch_style_quality.md "65C"): the Architectural style window's "Mass: Keep / Regroup
// by style". Keep (the default) says when the masses do not suit the picked style's type, with the numbers; a style that
// suits, or Regroup, says nothing; Build hands over the choice; the choice is remembered. DNURBS_PANEL_65C=1 runs only
// these; DNURBS_PANEL_65C_SHOT=<png> saves the window with the Keep warning showing.
#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QSettings>

#include <cstdio>
#include <cstdlib>

#include "ArchStyleWindow.h"
#include "Language.h"
#include "core/arch/ArchPreviews.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_arch_style_window_65c.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void archStyleWindow65cChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    QSettings().remove(QStringLiteral("archStyles"));
    std::string mass = "slab";
    std::string built;
    bool builtRegroup = false;
    int builds = 0;
    ArchStyleWindow::Hooks h;
    h.masses = [&] {
        ArchStyleWindow::Masses m;
        m.list = {dn::arch::previews::testMass(mass, 1000)};
        m.unitsPerMetre = 1000;
        m.what = QStringLiteral("the test %1").arg(QString::fromStdString(mass));
        return m;
    };
    h.build = [&](const std::string& id) {
        ++builds, built = id, builtRegroup = false;
        return QStringLiteral("built");
    };
    h.buildWith = [&](const std::string& id, bool regroup) {
        ++builds, built = id, builtRegroup = regroup;
        return QStringLiteral("built with");
    };
    h.selectionKey = [&] { return QString::fromStdString(mass); };
    {
        ArchStyleWindow w(nullptr, h);
        w.resize(1240, 800);
        w.show();
        w.showStyles({"beijing-siheyuan", "hakka-tulou", "jiangnan", "lingnan"});
        QApplication::processEvents();
        QComboBox* typology = w.findChild<QComboBox*>(QStringLiteral("archStyleTypology"));
        QLabel* warn = w.findChild<QLabel*>(QStringLiteral("archStyleTypeWarning"));
        CHECK(typology && warn);
        CHECK(typology && typology->count() == 2 && typology->currentIndex() == 0);  // Keep by default
        CHECK(!w.regroup());
        // Keep, the siheyuan picked, the slab 30 x 18 x 12 m: the warning with the numbers.
        CHECK(w.pick("beijing-siheyuan"));
        QApplication::processEvents();
        const QString t = w.typeWarning();
        std::printf("  65C: Keep warning: %s\n", t.toUtf8().constData());
        CHECK(!t.isEmpty() && warn && warn->isVisible());
        CHECK(t.contains(QStringLiteral("12")) && t.contains(QStringLiteral("4")));
        CHECK(dn::currentLanguage() == u"zh_CN" ? t.contains(QStringLiteral("约 4 层")) : t.contains(QStringLiteral("about 4 storeys")));
        if (const char* shot = std::getenv("DNURBS_PANEL_65C_SHOT"); shot && *shot) w.grab().save(QString::fromLocal8Bit(shot));
        // A style with no typology says nothing.
        w.showStyles({"modernist", "beijing-siheyuan"});
        CHECK(w.pick("modernist"));
        QApplication::processEvents();
        CHECK(w.typeWarning().isEmpty());
        // Regroup: no warning (the masses are laid out by the type), and Build hands it over.
        CHECK(w.pick("beijing-siheyuan"));
        CHECK(!w.typeWarning().isEmpty());
        w.setRegroup(true);
        QApplication::processEvents();
        CHECK(w.regroup() && w.typeWarning().isEmpty());
        w.buildCurrent();
        CHECK(builds == 1 && built == "beijing-siheyuan" && builtRegroup);
        w.setRegroup(false);
        w.buildCurrent();
        CHECK(builds == 2 && !builtRegroup);
        // A mass that suits: a one-storey 30 x 30 plot? The plot is 6 m high (2 storeys): still a warning; on a fresh
        // selection the window reads the masses again when it comes back to the front.
        mass = "plot";
        w.pick("hakka-tulou");
        QApplication::processEvents();
        CHECK(w.typeWarning().contains(QStringLiteral("2")));
        w.setRegroup(true);  // remembered for the next window
    }
    {
        ArchStyleWindow w2(nullptr, h);
        CHECK(w2.regroup());
        w2.setRegroup(false);
        CHECK(!QSettings().value(QStringLiteral("archStyles/regroup")).toBool());
    }
    QSettings().remove(QStringLiteral("archStyles"));
}
