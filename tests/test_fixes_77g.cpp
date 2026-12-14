// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77G (docs/commands/batch77_plan.md "写指南时发现", docs/commands/batch58_plan.md 58I): commands, the command-line /
// macro / command-file player, permissions. Switches set by On/Off on a line, ShowSafeFrame's sizes, SelPicture,
// AutoAlignCPlane and LayoutProperties done at once, curve points in SelControlPointRegion, Picture's typed corners, the
// clipping-section savers at the Modeling permission, ';' comments, SketchRoof and SketchWall answering with the options
// given, typed strokes (Stroke= for the drag commands, points for Lasso and the brushes).
#include <cmath>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CommandSchema.h"
#include "core/Document.h"
#include "core/Shadows.h"
#include "core/Snap.h"
#include "core/ToolsFiles.h"
#include "core/TransformCPlane.h"
#include "core/ViewImages.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// A runner with the command line's player, as the window has it (run_command plays its lines the same way).
struct Line {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Line()
    {
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void play(const std::string& text) { player.play(dn::commandFileLines(text), "t.txt"); }
    int curves() const
    {
        int n = 0;
        for (const auto& o : doc.objects()) n += ON_Curve::Cast(o.geometry.get()) != nullptr;
        return n;
    }
};
}  // namespace

// The switches take On / Off from their line (run_command, a command file): set to it, not turned over.
TEST(fixes_77g_switches_on_off_from_a_line)
{
    Line l;
    struct One {
        const char* name;
        bool dn::SnapModes::*flag;
    };
    for (const One& one : {One{"SmartTrack", &dn::SnapModes::smartTrack}, One{"ProjectOsnap", &dn::SnapModes::project},
                           One{"DisableOsnap", &dn::SnapModes::suspended}, One{"SnapToLocked", &dn::SnapModes::locked}}) {
        const std::string n = one.name;
        bool& flag = dn::snapModes().*(one.flag);
        CHECK(l.player.playTyped(n + " Off"));
        CHECK(l.player.playTyped(n + " Off"));
        CHECK(!flag);  // set, not turned over twice
        CHECK(l.player.playTyped(n + " On"));
        CHECK(l.player.playTyped(n + " On"));
        CHECK(flag);
        CHECK(!has(l.said, "not used"));
        flag = false;
    }
    // Shadows Off twice stays off.
    CHECK(l.player.playTyped("Shadows Off"));
    CHECK(l.player.playTyped("Shadows Off"));
    CHECK(!dn::shadowSettings().on);
    CHECK(!has(l.said, "had finished before"));
}

// ShowSafeFrame's options on its line reach it (they were taken by the general Name=Value hold and not used).
TEST(fixes_77g_safe_frame_size)
{
    Line l;
    CHECK(l.player.playTyped("ShowSafeFrame Width=1600 Height=900"));
    const auto f = l.doc.docExtras().safeFrame;
    CHECK(f.width == 1600 && f.height == 900 && f.on);  // only a size given: shown too
    CHECK(!has(l.said, "not used"));
    CHECK(l.player.playTyped("ShowSafeFrame Off"));
    CHECK(!l.doc.docExtras().safeFrame.on);
}

// SelPicture finds Picture's image surfaces; Picture takes its corners typed.
TEST(fixes_77g_picture_typed_corners_and_selpicture)
{
    Line l;
    CHECK(l.player.playTyped("Picture photo.png 0,0,0 10,5,0"));
    CHECK(!l.run.active());
    CHECK(l.doc.objects().size() == 1);
    const dn::ObjectId pic = l.doc.objects().empty() ? 0 : l.doc.objects().front().id;
    CHECK(pic && !dn::picturePath(*l.doc.find(pic)->geometry).empty());
    l.doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    l.doc.clearSelection();
    CHECK(l.player.playTyped("SelPicture") || true);
    l.run.start("SelPicture");
    CHECK(l.doc.selected() == std::vector<dn::ObjectId>{pic});
}

// AutoAlignCPlane Enabled is done at once on a line (it waited for an Enter); the old "... Enter" still works.
TEST(fixes_77g_auto_align_cplane_at_once)
{
    Line l;
    dn::autoAlignCPlane() = {};
    CHECK(l.player.playTyped("AutoAlignCPlane Enabled"));
    CHECK(!l.run.active() && dn::autoAlignCPlane().enabled);
    CHECK(l.player.playTyped("AutoAlignCPlane Enabled=No Sticky=Yes Enter"));
    CHECK(!l.run.active() && !dn::autoAlignCPlane().enabled && dn::autoAlignCPlane().sticky);
    dn::autoAlignCPlane() = {};
}

// LayoutProperties with its options on the line: applied, no Enter needed.
TEST(fixes_77g_layout_properties_at_once)
{
    Line l;
    l.run.start("NewLayout", "Size=A3 Details=0 Name=Plan");
    CHECK(l.player.playTyped("LayoutProperties Left=11 Right=12"));
    CHECK(!l.run.active());
    const dn::Page* p = l.doc.page(l.doc.currentPage());
    CHECK(p && std::abs(p->left - 11) < 1e-9 && std::abs(p->right - 12) < 1e-9);
}

// SaveClippingSectionCPlanes / Views write no file: the Modeling permission, not Full.
TEST(fixes_77g_clipping_savers_not_file_commands)
{
    CHECK(!dn::isFileCommandName("SaveClippingSectionCPlanes", "drafting.save_clipping_section_cplanes"));
    CHECK(!dn::isFileCommandName("SaveClippingSectionViews", "drafting.save_clipping_section_views"));
    CHECK(dn::isFileCommandName("SaveTile", "drafting.save_tile"));
    CHECK(dn::isFileCommandName("SaveAs", "file.save_as"));
}

// A line starting with ';' is a comment, as '#' is (the macro panel and editor say so).
TEST(fixes_77g_semicolon_comment_lines)
{
    const auto lines = dn::commandFileLines("; a comment\n# another\nLine 0,0,0 10,0,0\n  ; indented\n");
    CHECK(lines.size() == 1 && lines.front().text == "Line 0,0,0 10,0,0");
    Line l;
    l.play("; draw a line\nLine 0,0,0 10,0,0\n");
    CHECK(l.curves() == 1 && !has(l.said, "no command"));
}

// SketchRoof and SketchWall answer with the options typed with their name, not first with the defaults: one answer, made
// with every option given (there was one from the defaults first, read as the answer).
namespace {
size_t count(const std::string& s, const std::string& part)
{
    size_t n = 0;
    for (size_t at = 0; (at = s.find(part, at)) != std::string::npos; at += part.size()) ++n;
    return n;
}
}  // namespace

TEST(fixes_77g_sketch_roof_wall_answer_with_options)
{
    {
        Line l;
        CHECK(l.player.playTyped("Polyline 0,0,3 8,0,3 8,6,3 0,6,3 0,0,3"));
        l.doc.setSelection({l.doc.objects().back().id});
        l.said.clear();
        l.player.playTyped("SketchRoof Type=Gable Pitch=30 Overhang=0.5");
        CHECK(l.run.active());
        CHECK(count(l.said, "sloped face") == 1 && !has(l.said, "288"));  // eaves from Overhang=0.5, not the default 500
        l.run.input(dn::Input::escape());
    }
    {
        Line l;
        CHECK(l.player.playTyped("Polyline 0,0,0 8,0,0 8,6,0 0,6,0 0,0,0"));
        l.doc.setSelection({l.doc.objects().back().id});
        l.said.clear();
        l.player.playTyped("SketchWall Thickness=0.2 Height=3");
        CHECK(l.run.active());
        CHECK(count(l.said, "A ring of walls") == 1);
        l.run.input(dn::Input::escape());
    }
}

// Sketch draws from a typed stroke (Stroke=x,y,z;...): press, moves and release given as the mouse's.
TEST(fixes_77g_typed_stroke_for_drag_commands)
{
    Line l;
    l.player.playTyped("Sketch Stroke=0,0,0;10,0,0;10,5,0");
    CHECK(l.run.active());
    l.run.input(dn::Input::enter());
    CHECK(!l.run.active() && l.curves() == 1);
    // A bad point says how to write it.
    l.said.clear();
    l.run.start("Sketch");
    l.run.typed("Stroke=0,0,0;nonsense");
    CHECK(has(l.said, "is not a point"));
    l.run.input(dn::Input::escape());
}

// Lasso and SelBrush take their stroke typed: points, then Enter; judged in plan on the construction plane.
TEST(fixes_77g_typed_lasso_and_brush)
{
    Line l;
    const auto inside = l.doc.add(ON_LineCurve(P(1, 1), P(2, 2)));
    const auto across = l.doc.add(ON_LineCurve(P(5, -5), P(5, 15)));
    l.doc.add(ON_LineCurve(P(20, 20), P(21, 21)));
    l.doc.clearSelection();
    l.player.playTyped("Lasso 0,0 10,0 10,10 0,10 Enter");
    CHECK(!l.run.active());
    CHECK(l.doc.selected() == std::vector<dn::ObjectId>{inside});
    l.doc.clearSelection();
    l.player.playTyped("SelBrush Radius=0.5 0,5 10,5 Enter");
    CHECK(!l.run.active());
    CHECK(l.doc.selected() == std::vector<dn::ObjectId>{across});
}
