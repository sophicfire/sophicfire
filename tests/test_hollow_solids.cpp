// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card HARD, 12_void_inside (docs/commands/hard_cases.md): a solid with a hollow. A closed part of a Boolean's result
// whose faces face in is a hollow of the solid it lies in, one object with it: a box wholly inside a cube taken out;
// walls, a floor and a roof that close off a room, united. Saved and read again; cut into from outside.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/ToolsFiles.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Measure.h"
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
    // first minus cutter, as the command does it.
    bool difference(dn::ObjectId first, dn::ObjectId cutter)
    {
        said.clear();
        doc.setSelection({first});
        run.typed("BooleanDifference");
        doc.setSelection({cutter});
        run.input(dn::Input::enter());
        return !run.active();
    }
};

const ON_Brep* brepOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

int closedParts(const ON_Brep& b)
{
    ON_SimpleArray<ON_Brep*> parts;
    const int n = const_cast<ON_Brep&>(b).GetConnectedComponents(parts, true);
    for (int i = 0; i < parts.Count(); ++i) delete parts[i];
    return n == 0 ? 1 : n;
}

bool near(double a, double b, double by = 1e-6) { return std::abs(a - b) <= by * std::max(1.0, std::abs(b)); }

}  // namespace

TEST(hollow_solid_a_box_inside_taken_out)
{
    dn::initOpenNurbs();
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 10"));
    const dn::ObjectId cube = s.newest();
    CHECK(s.line("Box 4,4,4 6,6,4 2"));
    const dn::ObjectId inner = s.newest();
    CHECK(s.difference(cube, inner));
    std::printf("    BooleanDifference said: %s\n", s.all().c_str());
    CHECK(s.all().find("1 hollow inside") != std::string::npos);
    const dn::ObjectId made = s.newest();
    const ON_Brep* b = brepOf(s.doc, made);
    CHECK(b && b->IsSolid() && b->IsValid());
    if (!b) return;
    CHECK(closedParts(*b) == 2 && b->m_F.Count() == 12);
    CHECK(near(dn::brepVolume(*b).value, 992) && near(dn::brepAreaProperties(*b).size, 624));
    // Only the solid with its hollow is left of the two (the hollow is not an object of its own).
    int solids = 0;
    for (const dn::Object& o : s.doc.objects()) solids += ON_Brep::Cast(o.geometry.get()) != nullptr;
    CHECK(solids == 1);

    // Saved and read again.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_hollow_solid_test.3dm").string();
    std::string error;
    CHECK(dn::write3dm(s.doc, path, &error));
    dn::Document again;
    CHECK(dn::read3dm(again, path, &error));
    std::filesystem::remove(path);
    CHECK(again.objects().size() == 1);
    if (again.objects().size() == 1) {
        const ON_Brep* r = ON_Brep::Cast(again.objects().front().geometry.get());
        CHECK(r && r->IsSolid() && r->IsValid() && near(dn::brepVolume(*r).value, 992));
    }

    // Cut into from the top: the hollow becomes a pocket, one closed part, 4 less of volume (1 x 1 from z 6 to 10).
    CHECK(s.line("Box 4.5,4.5,5 5.5,5.5,5 6"));
    const dn::ObjectId drill = s.newest();
    CHECK(s.difference(made, drill));
    std::printf("    cut into from the top said: %s\n", s.all().c_str());
    CHECK(s.all().find("hollow") == std::string::npos);
    const ON_Brep* opened = brepOf(s.doc, s.newest());
    CHECK(opened && opened->IsSolid() && opened->IsValid());
    if (opened) CHECK(closedParts(*opened) == 1 && near(dn::brepVolume(*opened).value, 988));
}

// A second box taken out of the same cube, apart from the first hollow: two hollows.
TEST(hollow_solid_two_hollows)
{
    dn::initOpenNurbs();
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 10"));
    const dn::ObjectId cube = s.newest();
    CHECK(s.line("Box 1,1,1 3,3,1 2"));
    const dn::ObjectId one = s.newest();
    CHECK(s.difference(cube, one));
    const dn::ObjectId first = s.newest();
    CHECK(s.line("Box 6,6,6 8,8,6 2"));
    const dn::ObjectId two = s.newest();
    CHECK(s.difference(first, two));
    std::printf("    the second hollow said: %s\n", s.all().c_str());
    CHECK(s.all().find("2 hollows inside") != std::string::npos);
    const ON_Brep* b = brepOf(s.doc, s.newest());
    CHECK(b && b->IsSolid() && b->IsValid());
    if (b) CHECK(closedParts(*b) == 3 && near(dn::brepVolume(*b).value, 984));
}

// A floor, a roof and four walls united: one solid, the room inside it its hollow (10 cube, walls 1 thick: 1000 - 512).
TEST(hollow_solid_walls_that_close_off_a_room)
{
    dn::initOpenNurbs();
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 1"));
    CHECK(s.line("Box 0,0,9 10,10,9 1"));
    CHECK(s.line("Box 0,0,1 1,10,1 8"));
    CHECK(s.line("Box 9,0,1 10,10,1 8"));
    CHECK(s.line("Box 1,0,1 9,1,1 8"));
    CHECK(s.line("Box 1,9,1 9,10,1 8"));
    std::vector<dn::ObjectId> ids;
    for (const dn::Object& o : s.doc.objects()) ids.push_back(o.id);
    s.doc.setSelection(ids);
    CHECK(s.line("BooleanUnion"));
    std::printf("    BooleanUnion said: %s\n", s.all().c_str());
    CHECK(s.all().find("1 hollow inside") != std::string::npos);
    int solids = 0;
    const ON_Brep* b = nullptr;
    for (const dn::Object& o : s.doc.objects())
        if (const ON_Brep* one = ON_Brep::Cast(o.geometry.get())) b = one, ++solids;
    CHECK(solids == 1);
    CHECK(b && b->IsSolid() && b->IsValid());
    if (b) {
        std::printf("    %d closed parts, volume %.6f\n", closedParts(*b), dn::brepVolume(*b).value);
        CHECK(closedParts(*b) == 2 && near(dn::brepVolume(*b).value, 488));
    }
}
