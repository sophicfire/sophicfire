// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Markup (docs/commands/markup.md, section 5): marks worked out in the model, the record written, the command log.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Markup.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
};
// A Top view: 10 pixels a unit, the origin at (200, 200), y up.
dn::MarkupView topView(bool shaded = false)
{
    dn::MarkupView v;
    v.name = "Top";
    v.width = v.height = 400;
    v.project = [](const ON_3dPoint& p) { return ON_2dPoint(200 + 10 * p.x, 200 - 10 * p.y); };
    v.distance = [](const ON_3dPoint& p) { return 1000 - p.z; };
    v.ray = [](const ON_2dPoint& s) {
        const double x = (s.x - 200) / 10, y = (200 - s.y) / 10;
        return ON_Line(P(x, y, 1000), P(x, y, -1000));
    };
    v.shaded = shaded;
    return v;
}
ON_2dPoint S(double x, double y) { return ON_2dPoint(200 + 10 * x, 200 - 10 * y); }
dn::MarkupStroke circle(double cx, double cy, double r)
{
    dn::MarkupStroke s;
    s.view = 0;
    for (int i = 0; i <= 48; ++i) s.points.push_back(S(cx + r * std::cos(i * ON_PI / 24), cy + r * std::sin(i * ON_PI / 24)));
    return s;
}
std::string readFile(const std::filesystem::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
}  // namespace

TEST(markup_2_a_ring_finds_what_it_goes_round)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    s.type({"Sphere", "30,0,5", "5"});
    const auto ball = s.last();
    const auto r = dn::resolveMarkup(s.doc, topView(), circle(30, 0, 8));
    CHECK(r.closed && !r.targets.empty() && r.targets[0].id == ball && r.targets[0].type == "solid");
    bool boxIn = false;
    for (const auto& t : r.targets) boxIn = boxIn || t.id == box;
    CHECK(!boxIn);
    // A small ring inside a big face, with no line inside it: what lies under its middle.
    const auto r2 = dn::resolveMarkup(s.doc, topView(true), circle(5, 5, 1));
    CHECK(r2.closed && !r2.targets.empty() && r2.targets[0].id == box && r2.targets[0].face >= 0);
}

TEST(markup_3_points_land_on_the_surface)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto ball = s.last();
    const auto p = dn::markupPointAt(s.doc, topView(true), S(3, 0));
    CHECK(p.object == ball && p.face >= 0 && std::abs(p.world.DistanceTo(P(0, 0, 0)) - 5) < 1e-3);
    CHECK(std::abs(p.world.x - 3) < 1e-3 && p.world.z > 0);  // the side seen from above
    // Off everything: on the construction plane.
    const auto q = dn::markupPointAt(s.doc, topView(true), S(20, 7));
    CHECK(q.object == 0 && q.world.DistanceTo(P(20, 7, 0)) < 1e-9);
}

TEST(markup_arrow_text_and_line)
{
    Session s;
    s.type({"Line", "-20,0,0", "-20,20,0"});
    const auto line = s.last();
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    dn::MarkupStroke arrow;
    arrow.kind = dn::MarkupStroke::Kind::Arrow;
    arrow.view = 0;
    arrow.points = {S(20, 20), S(10, 10)};
    const auto ra = dn::resolveMarkup(s.doc, topView(), arrow);
    CHECK(ra.targets.size() == 1 && ra.targets[0].id == box);
    dn::MarkupStroke text;
    text.kind = dn::MarkupStroke::Kind::Text;
    text.view = 0;
    text.points = {S(-21, 10)};  // just beside the line
    text.text = "这根线";
    const auto rt = dn::resolveMarkup(s.doc, topView(), text);
    CHECK(rt.targets.size() == 1 && rt.targets[0].id == line && rt.targets[0].nearest.u != ON_UNSET_VALUE);
    // An open pen line crossing the line between its ends.
    dn::MarkupStroke pen;
    pen.view = 0;
    pen.points = {S(-25, 5), S(-15, 5)};
    const auto rp = dn::resolveMarkup(s.doc, topView(), pen);
    CHECK(!rp.closed && rp.targets.size() == 1 && rp.targets[0].id == line);
}

TEST(markup_6_command_log)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    s.type({"Line", "0,0,0"});
    s.run.input(dn::Input::escape());
    const auto log = s.run.recentLog();
    CHECK(log.size() >= 6 && log[0] == "Box" && log[1] == "  typed \"0,0\"" && log[4] == "Line");
    CHECK(log.back() == "  : Line: cancelled" || log[log.size() - 2] == "  Esc");
    // Only the last 50 commands are kept.
    for (int i = 0; i < 60; ++i) s.type({"Point", "1,1,1"});
    const auto many = s.run.recentLog();
    int commands = 0;
    for (const auto& l : many) commands += l.rfind("  ", 0) != 0;
    CHECK(commands == dn::CommandRunner::kLogCommands && many.front() == "Point");
}

TEST(markup_1_5_9_record_written_model_unchanged)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    s.type({"Line", "-20,0,0", "-20,20,0"});
    const auto line = s.last();
    s.doc.setState(line, true, false);
    s.doc.setSelection({box});
    const size_t before = s.doc.objects().size();
    dn::MarkupRecord r;
    r.note = "盒子的顶面 \"有问题\"";
    r.created = "2026-11-10 12:00:00";
    r.version = "test";
    r.views = {topView(true)};
    r.strokes = {circle(5, 5, 8)};
    r.log = s.run.recentLog();
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_markup_test";
    std::filesystem::remove_all(dir);
    const std::string problem = dn::writeMarkup(s.doc, r, dir.string());
    CHECK(problem.empty());
    CHECK(std::filesystem::exists(dir / std::filesystem::path(u8"模型.3dm")) && std::filesystem::exists(dir / std::filesystem::path(u8"说明.md")));
    const std::string json = readFile(dir / std::filesystem::path(u8"说明.json"));
    CHECK(json.find("\"note\": \"盒子的顶面 \\\"有问题\\\"\"") != std::string::npos);
    CHECK(json.find("\"selected\": [" + std::to_string(box) + "]") != std::string::npos);
    CHECK(json.find("\"targets\": [{\"id\": " + std::to_string(box)) != std::string::npos);
    // The hidden line is in the saved model.
    dn::Document back;
    const std::u8string m = (dir / std::filesystem::path(u8"模型.3dm")).u8string();
    CHECK(dn::read3dm(back, std::string(m.begin(), m.end())) && back.objects().size() == 2);
    // Nothing in the model changed.
    CHECK(s.doc.objects().size() == before && s.doc.selected() == std::vector<dn::ObjectId>{box} && s.doc.find(line)->hidden);
    std::filesystem::remove_all(dir);
}

TEST(markup_marks_numbered_ring_in_pieces_arrow_and_text)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    // A ring round the box's middle drawn in three strokes that do not quite meet, all numbered 1.
    auto arc = [](double a0, double a1) {
        dn::MarkupStroke st;
        st.view = 0;
        st.number = 1;
        for (int i = 0; i <= 12; ++i) {
            const double a = a0 + (a1 - a0) * i / 12;
            st.points.push_back(S(5 + 3 * std::cos(a), 5 + 3 * std::sin(a)));
        }
        return st;
    };
    dn::MarkupRecord r;
    r.views = {topView(true)};
    r.strokes = {arc(0, 2.0), arc(2.3, 4.2), arc(4.4, 6.0)};
    // An arrow from far off to the ring's edge (its tip in the air beside the box), and words by the arrow's tail.
    dn::MarkupStroke arrow;
    arrow.kind = dn::MarkupStroke::Kind::Arrow;
    arrow.view = 0;
    arrow.points = {S(30, 20), S(8.3, 5.2)};
    dn::MarkupStroke text;
    text.kind = dn::MarkupStroke::Kind::Text;
    text.view = 0;
    text.text = "这里需要改高点";
    text.points = {S(31, 22), S(31, 23.5), S(42, 21.5)};  // place, then its box
    r.strokes.push_back(arrow);
    r.strokes.push_back(text);
    const auto marks = dn::resolveMarks(s.doc, r);
    CHECK(marks.size() == 3);
    CHECK(marks[0].number == 1 && marks[0].strokes == 3 && marks[0].resolved.closed && !marks[0].meant.empty() &&
          marks[0].meant[0].id == box);
    CHECK(marks[1].number == 2 && marks[1].pointsAt == 1 && !marks[1].meant.empty() && marks[1].meant[0].id == box);
    CHECK(marks[2].number == 3 && marks[2].about == 2 && !marks[2].meant.empty() && marks[2].meant[0].id == box);
    const std::string text3 = dn::markupText(s.doc, r);
    CHECK(text3.find("1 圈，2 箭头，3 文字“这里需要改高点”") != std::string::npos);
}

TEST(markup_box_and_ellipse_tools_are_closed)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    s.type({"Sphere", "30,0,5", "5"});
    dn::MarkupRecord r;
    r.views = {topView()};
    dn::MarkupStroke rect;
    rect.view = 0;
    rect.shape = "rect";
    rect.points = {S(-2, 12), S(12, 12), S(12, -2), S(-2, -2), S(-2, 12)};
    r.strokes = {rect};
    const auto marks = dn::resolveMarks(s.doc, r);
    CHECK(marks.size() == 1 && marks[0].resolved.closed && marks[0].meant.size() == 1 && marks[0].meant[0].id == box);
    // An open C-shaped line still is not a ring when it covers only half way round.
    dn::MarkupStroke half;
    half.view = 0;
    for (int i = 0; i <= 20; ++i) half.points.push_back(S(30 + 8 * std::cos(i * ON_PI / 20), 8 * std::sin(i * ON_PI / 20)));
    CHECK(!dn::resolveMarkup(s.doc, topView(), half).closed);
}

namespace {
// A Front view: 10 pixels a unit, the origin at (200, 300), z up, looking along +y.
dn::MarkupView frontView()
{
    dn::MarkupView v;
    v.name = "Front";
    v.width = v.height = 400;
    v.project = [](const ON_3dPoint& p) { return ON_2dPoint(200 + 10 * p.x, 300 - 10 * p.z); };
    v.distance = [](const ON_3dPoint& p) { return p.y + 1000; };
    v.ray = [](const ON_2dPoint& s) {
        const double x = (s.x - 200) / 10, z = (300 - s.y) / 10;
        return ON_Line(P(x, -1000, z), P(x, 1000, z));
    };
    v.shaded = true;
    return v;
}
ON_2dPoint F(double x, double z) { return ON_2dPoint(200 + 10 * x, 300 - 10 * z); }
}  // namespace

TEST(markup_axis_line_and_turning_arrows)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "20"});
    const auto box = s.last();
    dn::MarkupRecord r;
    r.views = {frontView()};
    // 1: a line drawn up the middle of the box (a little wobbly).
    dn::MarkupStroke axis;
    axis.view = 0;
    axis.number = 1;
    for (int i = 0; i <= 20; ++i) axis.points.push_back(F(5 + 0.15 * std::sin(i), 1 + 0.9 * i));
    // 2: an arc across the front face, right to left, then a short head stroke by its end (drawn as two strokes).
    dn::MarkupStroke arc, head;
    arc.view = head.view = 0;
    arc.number = head.number = 2;
    for (int i = 0; i <= 30; ++i) {
        const double a = i * ON_PI / 30;
        arc.points.push_back(F(5 + 7 * std::cos(a), 15 + 1.5 * std::sin(a)));
    }
    head.points = {F(-1, 16.5), F(-2, 15), F(-0.5, 14.2)};
    r.strokes = {axis, arc, head};
    auto marks = dn::resolveMarks(s.doc, r);
    CHECK(marks.size() == 2);
    CHECK(marks[0].axisOf == box && marks[0].axisName == 'z' && marks[0].axis.from.DistanceTo(P(5, 5, 0)) < 1e-6 &&
          marks[0].axis.to.DistanceTo(P(5, 5, 20)) < 1e-6);
    // Right to left across the front (the side towards the viewer, -y): clockwise seen from above.
    CHECK(marks[1].drawnArrow && marks[1].turnOf == box && marks[1].turnAxisMark == 1 && marks[1].turnDegrees < -90);
    const std::string text = dn::markupText(s.doc, r);
    CHECK(text.find("从 z 正向那头看顺时针") != std::string::npos);
    // The same arc drawn left to right with its head as a hook in one stroke: the other way round.
    dn::MarkupStroke hook;
    hook.view = 0;
    hook.number = 2;
    for (int i = 30; i >= 0; --i) {
        const double a = i * ON_PI / 30;
        hook.points.push_back(F(5 + 7 * std::cos(a), 15 + 1.5 * std::sin(a)));
    }
    hook.points.push_back(F(11, 16.5));  // back up one side of the head
    r.strokes = {axis, hook};
    marks = dn::resolveMarks(s.doc, r);
    CHECK(marks.size() == 2 && marks[1].drawnArrow && marks[1].turnDegrees > 90);
    // A wiggly line that is no arrow and runs along no axis stays a plain line.
    dn::MarkupStroke wiggle;
    wiggle.view = 0;
    for (int i = 0; i <= 20; ++i) wiggle.points.push_back(F(1 + 0.4 * i, 10 + 3 * std::sin(i)));
    r.strokes = {wiggle};
    marks = dn::resolveMarks(s.doc, r);
    CHECK(marks.size() == 1 && !marks[0].drawnArrow && !marks[0].axisOf && !marks[0].turnOf);
}
