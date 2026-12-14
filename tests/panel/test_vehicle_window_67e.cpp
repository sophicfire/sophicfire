// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67E (docs/commands/batch67_vehicles.md "67E"): the Vehicle window. The category and its languages, the sliders by
// family starting at the category's values, a slider moved changes the Vehicle line (in the model's units), the glass
// height as roof less belt, the compared languages built side by side on a thread (the window answering all the while),
// the picked one's package and reflection checks, Build hands over the line. Called from the panel tests' main
// (tests/test_layers_panel.cpp); DNURBS_PANEL_67E=1 runs only these; DNURBS_PANEL_67E_SHOT=path keeps a picture.
#include <QApplication>
#include <QElapsedTimer>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "VehicleWindow.h"
#include "panel_wait.h"  // card 56A

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_vehicle_window_67e.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

}  // namespace

void vehicleWindowChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    QString built;
    VehicleWindow::Hooks h;
    h.unitsPerMetre = [] { return 1000.0; };
    h.build = [&](const QString& line) {
        built = line;
        return QStringLiteral("built");
    };
    VehicleWindow w(nullptr, h);
    CHECK(w.category() == "sedan");
    const auto fields = w.sliderFields();
    CHECK(std::find(fields.begin(), fields.end(), "wheelbase") != fields.end());
    CHECK(std::find(fields.begin(), fields.end(), "glass") != fields.end());
    CHECK(std::find(fields.begin(), fields.end(), "wheel_d") != fields.end());
    CHECK(w.commandLine() == QStringLiteral("Vehicle Type=sedan"));
    CHECK(w.setLanguage("wedge"));
    CHECK(!w.setLanguage("composite-era"));  // an aircraft language does not shape a sedan
    CHECK(w.language() == "wedge");
    CHECK(w.setValue("wheelbase", 3.0));
    CHECK(w.commandLine().contains(QStringLiteral("Language=wedge")));
    CHECK(w.commandLine().contains(QStringLiteral("Wheelbase=3000")));
    CHECK(w.setValue("glass", 0.4));
    CHECK(w.commandLine().contains(QStringLiteral("Belt=1050")));  // the sedan's roof 1.45 less 0.4
    w.setCompared({"", "wedge", "japanese"});
    CHECK(w.compared().size() == 3);
    // Card 56A: waits while the builder thread works (however loaded the machine), not for 120 s of wall time.
    const panelwait::Result r = panelwait::until([&] { return !w.busy() && w.picturesShown() == 6 && !w.checksText().isEmpty(); },
                                                 [&] { return w.busy(); });
    std::printf("  vehicle window: three built side by side in %lld ms (the longest event %lld ms, %.0f ms of the window's own work)\n",
                (long long)r.wallMs, (long long)r.longestWallMs, r.longestCpuMs);
    const bool done = r.done;
    CHECK(done);
    CHECK(w.checksText().contains(QStringLiteral("vehicle_package")));
    CHECK(w.checksText().contains(QStringLiteral("vehicle_surface")));
    CHECK(!w.board().isNull());
    w.buildCurrent();
    CHECK(built == w.commandLine());
    // An aircraft: its own sliders; a language that does not apply is dropped.
    CHECK(w.setCategory("airliner"));
    CHECK(w.language().empty());
    const auto af = w.sliderFields();
    CHECK(std::find(af.begin(), af.end(), "span") != af.end());
    CHECK(std::find(af.begin(), af.end(), "glass") == af.end());
    if (const char* shot = std::getenv("DNURBS_PANEL_67E_SHOT"); shot && *shot) {
        w.setCategory("sedan");
        w.setCompared({"", "streamline", "tailfin", "wedge"});
        w.show();
        panelwait::until([&] { return !w.busy() && w.picturesShown() == 8; });  // shown: the build starts on a timer
        w.grab().save(QString::fromUtf8(shot));
    }
    panelwait::until([&] { return !w.busy(); });
}
