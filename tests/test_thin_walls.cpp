// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card HARD, 12_sliver_walls (docs/commands/hard_cases.md): a difference that leaves walls two tolerances thick. It gave
// nothing and no error, and BooleanDifference then said "Nothing is left" and removed both solids. Now it is made (with
// OCCT's Boolean where the program has it) or refused with the reason, both solids kept: never nothing in silence.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Measure.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    dn::ObjectId newest() const
    {
        dn::ObjectId id = 0;
        for (const dn::Object& o : doc.objects()) id = std::max(id, o.id);
        return id;
    }
    std::string all() const
    {
        std::string s;
        for (const std::string& m : said) s += m + " | ";
        return s;
    }
    void difference(dn::ObjectId first, dn::ObjectId cutter)
    {
        said.clear();
        doc.setSelection({first});
        run.typed("BooleanDifference");
        doc.setSelection({cutter});
        run.input(dn::Input::enter());
    }
};

// What a thin-walled difference may do: make the walls (one closed solid of the volume wanted, the two used gone), or
// refuse and say that it is too thin (both solids still there).
void madeOrRefused(Session& s, dn::ObjectId first, dn::ObjectId cutter, double volume, const char* name)
{
    s.difference(first, cutter);
    const std::string said = s.all();
    std::printf("    %s: %s\n", name, said.c_str());
    CHECK(!s.run.active());
    CHECK(said.find("Nothing is left") == std::string::npos);
    const bool kept = s.doc.find(first) && s.doc.find(cutter);
    if (kept) {
        CHECK(said.find("thinner than ten tolerances") != std::string::npos);
        CHECK(s.doc.objects().size() == 2);
        return;
    }
    CHECK(s.doc.objects().size() == 1);
    const dn::Object* o = s.doc.find(s.newest());
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    CHECK(b && b->IsSolid() && b->IsValid());
    if (b) {
        const double v = dn::brepVolume(*b).value;
        std::printf("    %s: volume %.8f (wanted %.8f)\n", name, v, volume);
        CHECK(std::abs(v - volume) <= 0.002 * volume);
    }
}

}  // namespace

TEST(thin_walls_flat_pocket_two_tolerances)
{
    dn::initOpenNurbs();
    Session s;
    CHECK(std::abs(s.doc.absoluteTolerance() - 0.001) < 1e-12);
    CHECK(s.line("Box 0,0,0 10,10,0 10"));
    const dn::ObjectId cube = s.newest();
    CHECK(s.line("Box 0.002,0.002,0.002 9.998,9.998,0.002 10.998"));
    const dn::ObjectId pocket = s.newest();
    madeOrRefused(s, cube, pocket, 1000 - 9.996 * 9.996 * 9.998, "flat walls 0.002");
}

TEST(thin_walls_round_tube_two_tolerances)
{
    dn::initOpenNurbs();
    Session s;
    CHECK(s.line("Cylinder 0,0,0 5 10"));
    const dn::ObjectId rod = s.newest();
    CHECK(s.line("Cylinder 0,0,-1 4.998 12"));
    const dn::ObjectId bore = s.newest();
    madeOrRefused(s, rod, bore, ON_PI * (25 - 4.998 * 4.998) * 10, "round wall 0.002");
}

// Walls ten tolerances thick and more are made as before, by the own Boolean (no note about OCCT or thin walls).
TEST(thin_walls_twenty_tolerances_as_before)
{
    dn::initOpenNurbs();
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 10"));
    const dn::ObjectId cube = s.newest();
    CHECK(s.line("Box 0.02,0.02,0.02 9.98,9.98,0.02 10.98"));
    const dn::ObjectId pocket = s.newest();
    s.difference(cube, pocket);
    std::printf("    walls 0.02: %s\n", s.all().c_str());
    CHECK(s.all().find("thinner") == std::string::npos && s.all().find("OCCT") == std::string::npos);
    CHECK(s.doc.objects().size() == 1);
    const dn::Object* o = s.doc.find(s.newest());
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    CHECK(b && b->IsSolid() && b->IsValid());
    if (b) CHECK(std::abs(dn::brepVolume(*b).value - (1000 - 9.96 * 9.96 * 9.98)) < 1e-6);
}
