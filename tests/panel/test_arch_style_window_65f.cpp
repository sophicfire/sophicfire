// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65F (docs/commands/batch65_arch_style_quality.md "65F"): the Architectural style window's Mix (a second style and
// a weight slider), Work (the picked style's works), Strength (0-100 %) and Save as my style. Tuning builds nothing and
// the window still opens on its ready-made pictures; Preview builds the tuned style on demand; Build hands ArchStyle the
// composed options; Save keeps it among the user's styles. DNURBS_PANEL_65F=1 runs only these; DNURBS_PANEL_65F_SHOT=<png>
// saves the window tuned, with the tuned preview on the board.
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QTemporaryDir>
#include <QThread>

#include <cstdio>
#include <cstdlib>

#include "ArchStyleWindow.h"
#include "panel_wait.h"  // card 56A
#include "core/arch/ArchPreviews.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStyleOwn.h"
#include "../timing.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_arch_style_window_65f.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

bool waitPreview(ArchStyleWindow& w)
{
    for (int tries = 0; tries < 6000 && w.previewRunning(); ++tries) {  // card 56A: to its end; ten minutes only for a stuck run
        QApplication::processEvents();
        QThread::msleep(100);
    }
    QApplication::processEvents();
    return !w.previewRunning();
}
}  // namespace

void archStyleWindow65fChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    QSettings().remove(QStringLiteral("archStyles"));
    int builds = 0, buildsComposed = 0;
    std::string built, options;
    ArchStyleWindow::Hooks h;
    h.masses = [] {
        ArchStyleWindow::Masses m;
        m.list = {dn::arch::previews::testMass("slab", 1000)};
        m.unitsPerMetre = 1000;
        m.what = QStringLiteral("the test slab");
        return m;
    };
    h.build = [&](const std::string& id) {
        ++builds, built = id;
        return QStringLiteral("built");
    };
    h.buildWith = [&](const std::string& id, bool) {
        ++builds, built = id;
        return QStringLiteral("built with");
    };
    h.buildOptions = [&](const std::string& o, bool) {
        ++buildsComposed, options = o;
        return QStringLiteral("built composed");
    };
    h.selectionKey = [] { return QStringLiteral("slab"); };
    QElapsedTimer open;
    open.start();
    ArchStyleWindow w(nullptr, h);
    w.resize(1240, 860);
    w.show();
    w.showStyles({"le-corbusier", "art-deco", "tadao-ando", "beijing-siheyuan"});
    QApplication::processEvents();
    const qint64 ms = open.elapsed();
    std::printf("  65F: window with Mix / Work / Strength open with 4 pictures in %lld ms\n", (long long)ms);
    CHECK(ms < testing::loadScaled(1500));  // still the ready-made pictures: nothing built to open (card 75D: idle limit, by the load)
    CHECK(w.picturesShown() == 4 && w.shownAs("le-corbusier") == u"ready");
    auto* mixWith = w.findChild<QComboBox*>(QStringLiteral("archStyleMixWith"));
    auto* mixWeight = w.findChild<QSlider*>(QStringLiteral("archStyleMixWeight"));
    auto* work = w.findChild<QComboBox*>(QStringLiteral("archStyleWork"));
    auto* strength = w.findChild<QSlider*>(QStringLiteral("archStyleStrength"));
    auto* save = w.findChild<QPushButton*>(QStringLiteral("archStyleSave"));
    auto* note = w.findChild<QLabel*>(QStringLiteral("archStyleTuneNote"));
    CHECK(mixWith && mixWeight && work && strength && save && note);
    if (!(mixWith && mixWeight && work && strength && save && note)) return;
    CHECK(mixWith->count() > 200 && strength->value() == 100 && mixWeight->value() == 30);
    // As written: not tuned, Build as before.
    CHECK(w.pick("le-corbusier"));
    QApplication::processEvents();
    CHECK(!w.tuned() && w.composedOptions() == "Style=le-corbusier");
    w.buildCurrent();
    CHECK(builds == 1 && built == "le-corbusier" && buildsComposed == 0);
    // Work: the picked style's works.
    const auto works = w.works();
    CHECK(std::find(works.begin(), works.end(), "Villa Savoye") != works.end() && work->isEnabled());
    CHECK(w.setWork("Villa Savoye") && !w.setWork("Church of the Light"));
    CHECK(w.tuned() && w.composedOptions() == "Style=le-corbusier Work=Villa_Savoye");
    // Mix: a second style and its weight.
    CHECK(w.setMix("art-deco", 40));
    CHECK(w.composedOptions() == "Style=le-corbusier Mix=art-deco:0.40 Work=Villa_Savoye");
    CHECK(note->text().contains(QStringLiteral("40")));
    // Strength.
    w.setStrength(60);
    QApplication::processEvents();
    CHECK(w.composedOptions() == "Style=le-corbusier Mix=art-deco:0.40 Work=Villa_Savoye Strength=60");
    // Tuning built nothing: the board shows the style as written, marked tuned.
    CHECK(w.shownAs("le-corbusier") == u"ready" && builds == 1 && !w.previewRunning());
    // Build hands over the composed options.
    w.buildCurrent();
    CHECK(buildsComposed == 1 && options == "Style=le-corbusier Mix=art-deco:0.40 Work=Villa_Savoye Strength=60" && builds == 1);
    // Preview builds the tuned style on demand, on its thread.
    QElapsedTimer pt;
    pt.start();
    const double ownMs = panelwait::cpuMsOf([&] { w.previewCurrent(); });  // card 56A: the window's own work, not the wall
    CHECK(w.previewRunning() && ownMs < 500);
    CHECK(waitPreview(w));
    std::printf("  65F: tuned preview in %lld ms: %s\n", (long long)pt.elapsed(), w.status().toUtf8().constData());
    CHECK(w.shownAs("le-corbusier") == u"live");
    CHECK(w.composedOptions() == "Style=le-corbusier Mix=art-deco:0.40 Work=Villa_Savoye Strength=60");  // the preview kept the tuning
    if (const char* shot = std::getenv("DNURBS_PANEL_65F_SHOT"); shot && *shot) w.grab().save(QString::fromLocal8Bit(shot));
    // Another tuning: the picture made with the last one goes.
    w.setStrength(80);
    QApplication::processEvents();
    CHECK(w.shownAs("le-corbusier") == u"ready");
    // Another style picked: its own works; the work picked before was le-corbusier's.
    CHECK(w.pick("tadao-ando"));
    QApplication::processEvents();
    const auto works2 = w.works();
    CHECK(std::find(works2.begin(), works2.end(), "Church of the Light") != works2.end() && std::find(works2.begin(), works2.end(), "Villa Savoye") == works2.end());
    CHECK(w.composedOptions() == "Style=tadao-ando Mix=art-deco:0.40 Strength=80");
    // Back to plain.
    CHECK(w.setMix("", 40));
    w.setStrength(100);
    CHECK(!w.tuned());
    // Save as my style: into the user's folder (a scratch one here), listed and picked.
    QTemporaryDir dir;
    const std::string before = dn::arch::style::userFolder();
    dn::arch::style::setUserFolder(dir.path().toStdString());
    CHECK(w.pick("le-corbusier"));
    w.setStrength(70);
    CHECK(w.setMix("art-deco", 25));
    const std::string id = w.saveAsMine(QStringLiteral("Corbu deco 65F"));
    std::printf("  65F: saved: %s\n", w.status().toUtf8().constData());
    CHECK(id == "corbu-deco-65f");
    CHECK(QFile::exists(dir.filePath(QStringLiteral("corbu-deco-65f.json"))));
    CHECK(w.pick("corbu-deco-65f"));
    std::string why;
    dn::arch::style::Json own;
    CHECK(dn::arch::style::resolve("corbu-deco-65f", own, why));
    CHECK(dn::arch::style::text(own, "about", "name") == "Corbu deco 65F");
    // Saving without a folder says why.
    dn::arch::style::setUserFolder("");
    CHECK(w.saveAsMine(QStringLiteral("Nowhere")).empty() && w.status().contains(QStringLiteral("folder")));
    CHECK(dn::arch::style::removeUserStyle(dir.path().toStdString(), "corbu-deco-65f", why));
    dn::arch::style::setUserFolder(before);
    if (!before.empty()) dn::arch::style::loadUserStyles(before);
    else dn::arch::style::setOwnStyles(dn::arch::style::Origin::User, {});
}
