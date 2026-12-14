// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Clickable command options (docs/commands/clickable_options.md, section 6).
#include <cstdio>
#include "core/Check.h"
#include "core/CommandRunner.h"
#include "core/SoftTransform.h"
#include "core/commands/FilletEdgeCommand.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::ObjectId id = 0;
    Session()
    {
        id = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
        doc.select(id);
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    // Index of the option called `name` in the current prompt, or -1.
    int option(const std::string& name) const
    {
        const auto& o = run.prompt().options;
        for (std::size_t i = 0; i < o.size(); ++i)
            if (o[i].name == name) return int(i);
        return -1;
    }
    std::string value(const std::string& name) const
    {
        const int i = option(name);
        return i < 0 ? "?" : run.prompt().options[std::size_t(i)].value;
    }
};
}  // namespace

TEST(options_1_circle_vertical_toggles)
{
    Session s;
    s.type({"Circle"});
    CHECK(s.value("Vertical") == "No");
    CHECK(s.run.chooseOption(std::size_t(s.option("Vertical"))));
    CHECK(s.value("Vertical") == "Yes");
}

TEST(options_2_circle_2point)
{
    Session s;
    s.type({"Circle"});
    CHECK(s.run.chooseOption(std::size_t(s.option("2Point"))));
    s.type({"0,0", "10,0"});
    CHECK(!s.run.active());
    const auto* c = ON_ArcCurve::Cast(s.doc.objects().back().geometry.get());
    CHECK(c && c->m_arc.Center().DistanceTo(ON_3dPoint(5, 0, 0)) < 1e-9 && std::abs(c->m_arc.Radius() - 5) < 1e-9);
}

TEST(options_3_polyline_close)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "10,10"});
    CHECK(s.option("Close") >= 0);
    CHECK(s.run.chooseOption(std::size_t(s.option("Close"))));
    CHECK(!s.run.active());
    const auto* pl = ON_PolylineCurve::Cast(s.doc.objects().back().geometry.get());
    CHECK(pl && pl->IsClosed());
}

TEST(options_4_rotate_copy)
{
    Session s;
    s.type({"Rotate"});
    CHECK(s.value("Copy") == "No");
    CHECK(s.run.chooseOption(std::size_t(s.option("Copy"))));
    CHECK(s.value("Copy") == "Yes");
}

// Clicking every option of every command's first prompt does exactly what typing its name does.
TEST(options_5_click_equals_typing)
{
    int compared = 0;
    for (const std::string& name : dn::implementedCommands()) {
        Session probe;
        probe.run.typed(name);
        if (!probe.run.active()) continue;
        const std::size_t n = probe.run.prompt().options.size();
        for (std::size_t i = 0; i < n; ++i) {
            Session clicked, typed;
            clicked.run.typed(name);
            typed.run.typed(name);
            const std::string optName = typed.run.prompt().options[i].name;
            CHECK(clicked.run.chooseOption(i));
            typed.run.typed(optName);
            CHECK(clicked.run.active() == typed.run.active());
            if (clicked.run.promptLine() != typed.run.promptLine()) std::fprintf(stderr, "  %s / %s: \"%s\" vs \"%s\"\n", name.c_str(), optName.c_str(), clicked.run.promptLine().c_str(), typed.run.promptLine().c_str());
            CHECK(clicked.run.promptLine() == typed.run.promptLine());
            CHECK(clicked.doc.objects().size() == typed.doc.objects().size());
            ++compared;
        }
    }
    CHECK(compared >= 10);
    dn::checkNewObjects() = false;  // typing CheckNewObjects above turned the program-wide switch on
    dn::setSoftTransform({});  // ToggleSoftTransform and DragStrength above changed these program-wide states too
    dn::setDragStrength(1);
    dn::FilletEdgeCommand::resetOptions();  // FilletEdge's Variable, ChamferEdge's Style and Flip above (batch 25D)
}

TEST(options_6_out_of_range_or_idle)
{
    Session s;
    CHECK(!s.run.chooseOption(0));  // no command
    s.type({"Circle"});
    const std::string before = s.run.promptLine();
    CHECK(!s.run.chooseOption(99));
    CHECK(s.run.promptLine() == before);
    CHECK(s.run.active());
}
