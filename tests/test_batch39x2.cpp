// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39X2 (docs/commands/batch39_plan.md, "39X2 建模思路面板"): the storyboard kept with the model. Its data reads back
// as written (39X's strategy format plus frames, lines with closed / curve, joins); a line clicked back to its start
// closes into a face; line ends dragged together join; a change marks the built frames from it on stale and only those
// are built again; the AI's write keeps the meaning of the user's frames and the lines the user drew.
#include <string>

#include "core/Storyboard.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

using namespace dn::board;

Board chair()
{
    Board b;
    b.kind = "armchair";
    b.symmetry = "x=0";
    b.approach = "SubD box modeling";
    b.why = "one cast piece";
    b.images = {"chair.webp"};
    Frame f1, f2, f3;
    f1.title = "seat", f1.method = "SubD plane";
    f2.title = "legs", f2.does = "extrude the corner faces down", f2.method = "Extrude SubD faces";
    f3.title = "arms", f3.does = "extrude the sides up, merge at the back", f3.method = "Extrude and merge";
    b.frames = {f1, f2, f3};
    Line seat;
    seat.id = "seat", seat.frame = 0, seat.closed = true, seat.curve = false, seat.points = {{352, 600}, {792, 604}, {930, 528}, {528, 522}};
    Line leg;
    leg.id = "leg", leg.frame = 1, leg.points = {{352, 606}, {268, 790}, {168, 1036}};
    Line al, ar;
    al.id = "al", al.frame = 2, al.points = {{360, 588}, {372, 330}, {968, 214}};
    ar.id = "ar", ar.frame = 2, ar.points = {{640, 506}, {760, 352}, {968, 214}};
    b.lines = {seat, leg, al, ar};
    b.joins = {{"al", "ar", 1, 1}};
    b.state = "draft";
    return b;
}

}  // namespace

TEST(batch39x2_board_reads_back)
{
    Board b = chair();
    b.frames[0].built = true;
    b.frames[0].result = "iVBORw0KGgo=";
    const std::string text = dn::json::write(boardJson(b));
    const auto v = dn::json::parse(text);
    CHECK(v.has_value());
    std::string why;
    const auto back = readBoard(*v, &why);
    CHECK(back && why.empty());
    CHECK(back && back->kind == "armchair" && back->symmetry == "x=0" && back->approach == "SubD box modeling" && back->state == "draft");
    CHECK(back && back->frames.size() == 3 && back->frames[1].method == "Extrude SubD faces" && back->frames[0].built &&
          back->frames[0].result == "iVBORw0KGgo=");
    CHECK(back && back->lines.size() == 4 && back->lines[0].closed && !back->lines[0].curve && back->lines[1].curve && !back->lines[1].closed);
    CHECK(back && back->joins.size() == 1 && back->joins[0].a == "al" && back->joins[0].bEnd == 1);
    // the strategy is 39X's: steps are the frames' titles
    const dn::json::Value s = strategyJson(b);
    CHECK(s.str("approach") == "SubD box modeling" && s.get("steps") && s.get("steps")->items.size() == 3 && s.get("steps")->items[2].s == "arms");
    // results only flagged for MCP
    const dn::json::Value flagged = boardJson(b, false);
    CHECK(flagged.get("frames")->items[0].get("result")->isBool());
    // the join says where it is
    CHECK(flagged.get("joins")->items[0].get("at")->items[0].n == 968);
}

TEST(batch39x2_board_refuses_wrong_shapes)
{
    std::string why;
    CHECK(!readBoard(*dn::json::parse(R"({"frames": [{"title": "a"}], "lines": [{"frame": 0, "points": [[1, 2]]}]})"), &why) &&
          why.find("2 points") != std::string::npos);
    CHECK(!readBoard(*dn::json::parse(R"({"frames": [{"title": "a"}], "lines": [{"frame": 0, "closed": true, "points": [[1,2],[3,4]]}]})"), &why) &&
          why.find("3 points") != std::string::npos);
    CHECK(!readBoard(*dn::json::parse(R"({"frames": [{"title": "a"}], "lines": [{"frame": 3, "points": [[1,2],[3,4]]}]})"), &why) &&
          why.find("frame") != std::string::npos);
    CHECK(!readBoard(*dn::json::parse(R"({"frames": [{"title": "a"}], "lines": [{"points": [[1,"x"],[3,4]]}]})"), &why));
    CHECK(!readBoard(*dn::json::parse(R"({"state": "maybe"})"), &why));
    CHECK(!readBoard(*dn::json::parse(R"({"frames": [{"title": "a"}], "lines": [{"id": "a", "points": [[1,2],[3,4]]}], "joins": [{"a": "a", "b": "z"}]})"), &why));
    // an empty user frame (just added) reads back
    CHECK(readBoard(*dn::json::parse(R"({"frames": [{"source": "user"}]})"), &why).has_value());
    // ids given twice or left out are made unique
    const auto ids = readBoard(*dn::json::parse(R"({"frames": [{"title": "a"}], "lines": [{"points": [[1,2],[3,4]]}, {"id": "l1", "points": [[1,2],[3,4]]}]})"), &why);
    CHECK(ids && ids->lines.size() == 2 && ids->lines[0].id != ids->lines[1].id);
}

TEST(batch39x2_closed_line_is_a_face)
{
    Line l;
    l.points = {{0, 0}, {100, 0}, {100, 100}, {3, 4}};
    CHECK(closeIfBack(l, 10) && l.closed && l.points.size() == 3);
    Line open;
    open.points = {{0, 0}, {100, 0}, {100, 100}, {40, 40}};
    CHECK(!closeIfBack(open, 10) && !open.closed && open.points.size() == 4);
    Line shortLine;  // two clicks and back is not a face
    shortLine.points = {{0, 0}, {100, 0}, {1, 1}};
    CHECK(!closeIfBack(shortLine, 10) && !shortLine.closed);
}

TEST(batch39x2_ends_join)
{
    Board b = chair();
    b.joins.clear();
    // the right arm's end dragged near the left arm's end: snapped and joined
    b.lines[3].points.back() = {960, 220};
    CHECK(snapEnd(b, "ar", 1, 12));
    CHECK(b.lines[3].points.back().x == 968 && b.lines[3].points.back().y == 214);
    CHECK(b.joins.size() == 1 && joinPoint(b, b.joins[0]).has_value());
    CHECK(!snapEnd(b, "ar", 1, 12) || b.joins.size() == 1);  // not joined twice
    // too far: not joined; a closed line's corners never join
    CHECK(!snapEnd(b, "leg", 1, 12));
    // dragged away again: the join goes
    b.lines[3].points.back() = {900, 300};
    dropBrokenJoins(b, 0.5);
    CHECK(b.joins.empty());
    CHECK(newLineId(b) == "l1");
}

TEST(batch39x2_only_changed_frames_run_again)
{
    Board b = chair();
    CHECK(firstToRun(b, 2) == 0);
    for (Frame& f : b.frames) f.built = true;
    CHECK(firstToRun(b, 2) == -1);
    markChanged(b, 1, "moved a point of leg in frame 2");
    CHECK(!b.frames[0].stale && b.frames[1].stale && b.frames[2].stale);
    CHECK(firstToRun(b, 0) == -1);  // up to frame 1: nothing to build
    CHECK(firstToRun(b, 2) == 1);   // up to frame 3: from frame 2
    CHECK(b.userChanged && b.userChanges.size() == 1 && b.revision == 1);
    markChanged(b, 1, "moved a point of leg in frame 2");  // said once
    CHECK(b.userChanges.size() == 1 && b.revision == 2);
}

TEST(batch39x2_ai_write_keeps_the_users)
{
    Board current = chair();
    current.frames[1].source = "user";
    current.frames[1].does = "the user's legs";
    current.frames[1].method = "";
    current.lines[1].source = "user";
    current.buildWithoutConfirm = true;
    Frame mine;
    mine.title = "back hole";
    mine.source = "user";
    current.frames.push_back(mine);
    Board incoming = chair();
    incoming.frames[1].does = "the AI's legs";
    incoming.frames[1].method = "Extrude SubD faces";
    incoming.frames[1].note = "the front legs are longer than the back ones";
    incoming.lines.erase(incoming.lines.begin() + 1);  // the AI drew no leg line
    std::vector<std::string> kept;
    const Board out = mergeAiWrite(current, incoming, &kept);
    CHECK(out.frames.size() == 4 && out.frames[3].title == "back hole" && out.frames[3].source == "user");
    CHECK(out.frames[1].does == "the user's legs" && out.frames[1].method == "Extrude SubD faces" && out.frames[1].source == "user" &&
          out.frames[1].note == "the front legs are longer than the back ones");
    CHECK(out.frames[0].source == "ai" && out.frames[2].does == "extrude the sides up, merge at the back");
    int userLines = 0;
    for (const Line& l : out.lines) userLines += l.source == "user";
    CHECK(userLines == 1 && out.lines.size() == 4);
    CHECK(!kept.empty() && !out.userChanged && out.revision == current.revision + 1);
    CHECK(out.state == "confirmed");  // the user chose to build without confirming
    current.buildWithoutConfirm = false;
    CHECK(mergeAiWrite(current, incoming, nullptr).state == "draft");
}
