// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 75D (docs/commands/batch75_leftover_fixes.md, "75D 清单"): tests that failed only under load or only after
// other tests. Here: the shared timing helper (tests/timing.h), and MassForm's remembered lengths, which a test before
// curved_59e_massform_form left in metres for its millimetre model (a real bug: the same for a user moving from a
// metre model to a millimetre one).
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/ToolsFiles.h"
#include "testing.h"
#include "timing.h"

namespace {

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        player.onMessage([this](const std::string& s) { said.push_back(s); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::setHistoryMessages([this](const std::string& s) { said.push_back(s); });
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        return out;
    }
};

double topOfMasses(const dn::Document& doc)
{
    ON_BoundingBox bb;
    for (const auto& o : doc.objects())
        if (o.name.rfind("Mass /", 0) == 0) bb.Union(o.geometry->BoundingBox());
    return bb.IsValid() ? bb.m_max.z : -1;
}

}  // namespace

TEST(u75d_massform_remembers_lengths_in_any_units)
{
    // A metre model first: StoreyHeight 3.5 m, Height 31.5 m, remembered.
    {
        Session s;
        s.doc.setUnits(ON::LengthUnitSystem::Meters);
        s.line("Rectangle 0,0,0 30,18,0");
        s.line("SelLast");
        const std::string said = s.line("MassForm Ops=lean=12,toward=E,from=3 Height=31.5 StoreyHeight=3.5 Enter");
        CHECK(has(said, "MassForm: 1 pieces"));
    }
    // Then a millimetre model: the remembered lengths are 31500 and 3500 there (before: 31.5 and 3.5 millimetres, and
    // a 36 m form "at most 300 storeys").
    Session s;
    s.doc.setUnits(ON::LengthUnitSystem::Millimeters);
    s.line("Rectangle 0,0,0 30000,20000,0");
    s.line("SelLast");
    std::string said = s.line("MassForm Form=flow,swell=0.12,top=0.7,sway=4000 Height=36000 Enter");
    if (!has(said, "MassForm: 1 pieces")) std::printf("    %s\n", said.c_str());
    CHECK(has(said, "MassForm: 1 pieces"));
    CHECK(std::abs(topOfMasses(s.doc) - 36000) < 50);
    s.run.typed("MassForm");
    const std::string p = s.run.promptLine();
    CHECK(has(p, "StoreyHeight=3500") && has(p, "Height=36000"));
    if (!has(p, "StoreyHeight=3500")) std::printf("    %s\n", p.c_str());
    s.run.input(dn::Input::escape());
    // And back in metres: 3.5 again.
    Session m;
    m.doc.setUnits(ON::LengthUnitSystem::Meters);
    m.run.typed("MassForm");
    CHECK(has(m.run.promptLine(), "StoreyHeight=3.5") && has(m.run.promptLine(), "Height=36"));
    m.run.input(dn::Input::escape());
}

TEST(u75d_timing_helper)
{
    // The factor: at least 1, at most 8, and DNURBS_TEST_TIME_SCALE sets it.
    const double f = testing::loadFactor();
    CHECK(f >= 1 && f <= 8);
    const char* was = std::getenv("DNURBS_TEST_TIME_SCALE");
    const std::string keep = was ? was : "";
    setenv("DNURBS_TEST_TIME_SCALE", "3", 1);
    CHECK(testing::loadFactor() == 3 && testing::loadScaled(2) == 6 * testing::guardFactor());  // card 56A: x4 outside the bench run
    // Waiting is not work: a sleeping thread's 0.3 s of wall time are not counted against a 0.1 s limit.
    testing::Stopwatch w;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(w.wall() >= 0.29 && w.cpu() < 0.1 && w.work() < 0.1);
    CHECK(w.within(0.1 / 3));  // 0.1 s with the factor 3, and nearly nothing done
    // Work is: a busy loop of 0.2 s is over a 0.01 s limit even with the factor.
    w.restart();
    volatile double x = 0;
    while (w.cpu() < 0.2) x = x + std::sqrt(x + 1);
    CHECK(w.work() > w.limit(0.01));  // what within(0.01) would refuse (not called: it would print "slow")
    if (was) setenv("DNURBS_TEST_TIME_SCALE", keep.c_str(), 1);
    else unsetenv("DNURBS_TEST_TIME_SCALE");
}
