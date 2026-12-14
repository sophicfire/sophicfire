// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 29A (docs/commands/mcp_ai_round3.md, acceptance rows 1-4): -Layer ends with one Enter, Layer names the ways that
// work, Text SingleLine, Inset Corners=Lines, TweenCurves between a line and an arc stays open, InsertKnot and
// RemoveKnot take typed points, SelGroup regardless of case. Each run as MCP's run_command plays a line.
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Run()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    // Plays one line; true when it ran to its end (nothing left waiting).
    bool line(const std::string& text)
    {
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    int layer(const std::string& name) const
    {
        for (int i = 0; i < int(doc.layers().size()); ++i)
            if (doc.layers()[size_t(i)].name == name) return i;
        return -1;
    }
    int count(const char* kind) const
    {
        int n = 0;
        for (const auto& o : doc.objects())
            if (std::string(kind) == "curve" ? ON_Curve::Cast(o.geometry.get()) != nullptr
                                             : ON_Text::Cast(o.geometry.get()) != nullptr)
                ++n;
        return n;
    }
};

int faceCount(const dn::Document& doc)
{
    for (const auto& o : doc.objects())
        if (const auto* b = ON_Brep::Cast(o.geometry.get())) return b->m_F.Count();
    return -1;
}

int topFace(const ON_Brep& b)
{
    for (int i = 0; i < b.m_F.Count(); ++i) {
        ON_Plane pl;
        if (!b.m_F[i].SurfaceOf()->IsPlanar(&pl, 1e-9)) continue;
        if (b.m_F[i].m_bRev) pl.Flip();
        if (pl.zaxis.z > 0.99) return i;
    }
    return -1;
}

int cvCount(const dn::Document& doc)
{
    const auto* c = ON_Curve::Cast(doc.objects().front().geometry.get());
    ON_NurbsCurve n;
    return c && c->GetNurbForm(n) ? n.CVCount() : -1;
}

}  // namespace

TEST(b29a_1_dash_layer_new_one_enter)
{
    Run r;
    const size_t before = r.doc.layers().size();
    CHECK(r.line("-Layer New Walls Enter"));  // row 1: done at once, not waiting on the optional colour
    CHECK(r.doc.layers().size() == before + 1 && r.layer("Walls") >= 0);
    // A colour after the name is still taken, and a later option after that.
    CHECK(r.line("-Layer New Glass #1f6feb Current Glass Enter"));
    const int glass = r.layer("Glass");
    CHECK(glass >= 0 && r.doc.currentLayer() == glass && r.doc.layers()[size_t(glass)].color.Blue() == 0xeb);
    // The window's command line gives the words after the name to the command's start: Enter among them too.
    r.run.start("-Layer", "New Roof Enter");
    CHECK(!r.run.active() && r.layer("Roof") >= 0);
    // Enter in the middle of another option is still "not finished".
    r.run.start("-Layer", "Color");
    r.run.input(dn::Input::enter());
    CHECK(r.run.active());
    r.run.input(dn::Input::enter());
    CHECK(!r.run.active());
}

TEST(b29a_layer_names_the_ways_that_work)
{
    Run r;
    // Batch 31C: Layer finished (it listed the layers); the words left are a note with the hint, not a failure.
    CHECK(r.line("Layer New Walls"));
    const std::string why = r.player.note();
    CHECK(why.find("had finished before \"New Walls\"") != std::string::npos);
    CHECK(why.find("-Layer New") != std::string::npos && why.find("ChangeLayer New") != std::string::npos);
    CHECK(r.layer("Walls") < 0);
    // The way it names works.
    CHECK(r.line("Box 0,0,0 10,10,0 5"));
    r.doc.select(r.doc.objects().front().id);
    CHECK(r.line("ChangeLayer New Walls"));
    const int walls = r.layer("Walls");
    CHECK(walls >= 0 && r.doc.objects().front().layer == walls);
}

TEST(b29a_text_singleline)
{
    Run r;
    int asked = 0;
    r.run.setAnnotationAsker([&](const dn::AnnotationRequest& q) -> std::optional<dn::AnnotationRequest> {
        ++asked;
        dn::AnnotationRequest a = q;
        a.text = "from the window";
        return a;
    });
    CHECK(r.line("Text SingleLine 0,0,0 Hello"));  // typed alone: no window, the next word is the text
    CHECK(asked == 0 && r.count("text") == 1);
    CHECK(r.line("Text SingleLine=Yes 5,0,0 World"));
    CHECK(asked == 0 && r.count("text") == 2);
    CHECK(r.line("Text 10,0,0"));  // without it the window still asks
    CHECK(asked == 1 && r.count("text") == 3);
    CHECK(r.line("-Text 15,0,0 Dash"));
    CHECK(asked == 1 && r.count("text") == 4);
}

TEST(b29a_4_inset_corners_lines)
{
    // Corners is remembered when Inset finishes: each run's start and its face count. Ends with None, the default.
    const std::vector<std::pair<const char*, int>> runs = {
        {"", 7}, {"Corners=Lines", 10}, {"Corners=None", 7}, {"Corners", 10}, {"", 10}, {"Corners=None", 7}};
    for (const auto& [opt, faces] : runs) {
        Run r;
        CHECK(r.line("Box 0,0,0 10,10,0 10"));
        const auto& o = r.doc.objects().front();
        const int top = topFace(*ON_Brep::Cast(o.geometry.get()));
        r.player.play(dn::commandFileLines(std::string("Inset ") + opt), "test");
        CHECK(r.run.active());
        r.run.input(dn::Input::pickedFace(o.id, top, ON_3dPoint(5, 5, 10)));
        r.run.input(dn::Input::enter());
        r.run.input(dn::Input::typed("2"));
        CHECK(!r.run.active());
        // Card inset.md: the default is None (修正 2026-11-11): 7 faces; Lines: 10.
        CHECK(faceCount(r.doc) == faces);
    }
}

TEST(b29a_2_tween_line_arc_open)
{
    Run r;
    CHECK(r.line("Line 0,0,0 10,0,0"));
    CHECK(r.line("Arc 0,10,0 10,10,0 90"));
    const auto a = r.doc.objects()[0].id, b = r.doc.objects()[1].id;
    r.player.play(dn::commandFileLines("TweenCurves Number=3 MatchMethod=Auto"), "test");
    CHECK(r.run.active());
    r.run.input(dn::Input::pickedCurve(a, ON_3dPoint(1, 0, 0)));
    const auto* arc = ON_Curve::Cast(r.doc.find(b)->geometry.get());
    r.run.input(dn::Input::pickedCurve(b, arc->PointAt(arc->Domain().ParameterAt(0.1))));
    r.run.input(dn::Input::enter());
    CHECK(!r.run.active());
    CHECK(r.doc.objects().size() == 5);
    for (size_t i = 2; i < r.doc.objects().size(); ++i) {
        const auto* c = ON_Curve::Cast(r.doc.objects()[i].geometry.get());
        CHECK(c && !c->IsClosed());
        if (c) CHECK(c->PointAtStart().DistanceTo(c->PointAtEnd()) > 5);
    }
}

TEST(b29a_3_knots_typed_points)
{
    Run r;
    CHECK(r.line("Curve 0,0,0 5,5,0 10,0,0 15,5,0 20,0,0 Enter"));
    const int before = cvCount(r.doc);
    r.doc.select(r.doc.objects().front().id);
    CHECK(r.line("InsertKnot 6,3,0 Enter"));  // row 3
    CHECK(cvCount(r.doc) == before + 1);
    r.doc.select(r.doc.objects().front().id);
    CHECK(r.line("RemoveKnot 10,2.5,0 Enter"));
    CHECK(cvCount(r.doc) == before);
    // Words that are neither an option nor a point are still refused.
    r.doc.select(r.doc.objects().front().id);
    r.player.play(dn::commandFileLines("InsertKnot nonsense"), "test");
    CHECK(r.run.active());
    r.run.input(dn::Input::escape());
}

TEST(b29a_selgroup_any_case)
{
    Run r;
    CHECK(r.line("Box 0,0,0 10,10,0 5"));
    CHECK(r.line("Line 0,0,0 10,0,0"));
    CHECK(r.line("Line 0,5,0 10,5,0"));
    r.doc.clearSelection();
    for (const auto& o : r.doc.objects())
        if (ON_Curve::Cast(o.geometry.get())) r.doc.select(o.id);
    CHECK(r.line("Group Parts"));
    r.doc.clearSelection();
    CHECK(r.line("SelGroup parts"));
    CHECK(r.doc.selected().size() == 2);
    r.doc.clearSelection();
    CHECK(r.line("SelGroup PARTS"));
    CHECK(r.doc.selected().size() == 2);
    CHECK(!r.line("SelGroup Nothing"));
}
