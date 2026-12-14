// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39X3 (docs/commands/batch39_plan.md, "39X3 分镜面板收尾"): the storyboard's last pieces in the core. A change of the
// board (a document text) is one undo step, taken back and made again in time order with the model's steps; the model is
// put back to the objects kept after a built frame as one undoable change; which frame to go back to when frames are
// built again; the board says where it went back to.
#include <string>

#include "core/Document.h"
#include "core/NamedItems.h"
#include "core/Storyboard.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

using namespace dn::board;

dn::ObjectId addLine(dn::Document& doc, double x)
{
    const ON_LineCurve c(ON_3dPoint(x, 0, 0), ON_3dPoint(x, 10, 0));
    return doc.add(c);
}

Board threeFrames()
{
    Board b;
    b.frames.resize(3);
    for (int i = 0; i < 3; ++i) b.frames[i].title = "frame " + std::to_string(i + 1), b.frames[i].method = "m";
    b.state = "done";
    return b;
}

}  // namespace

TEST(batch39x3_board_change_is_an_undo_step)
{
    dn::Document doc;
    const std::string key = kStoryboardKey;
    doc.beginUndo("Line");
    addLine(doc, 0);
    doc.endUndo();
    doc.changeDocumentText(key, "{\"state\":\"draft\"}", "Storyboard: the AI's draft");
    CHECK(doc.undoCount() == 2 && doc.undoName() == "Storyboard: the AI's draft");
    doc.changeDocumentText(key, "{\"state\":\"draft\"}", "Storyboard: nothing");  // the same value: no step
    CHECK(doc.undoCount() == 2);
    doc.beginUndo("Line");
    addLine(doc, 5);
    doc.endUndo();
    doc.changeDocumentText(key, "{\"state\":\"confirmed\"}", "Storyboard: confirmed");
    CHECK(doc.undoCount() == 4);
    // taken back in time order: the board's step, the model's, the board's, the model's
    CHECK(doc.undo() && dn::documentTextValue(doc, key) == "{\"state\":\"draft\"}" && doc.objects().size() == 2);
    CHECK(doc.undo() && doc.objects().size() == 1 && dn::documentTextValue(doc, key) == "{\"state\":\"draft\"}");
    bool found = true;
    CHECK(doc.undo() && (dn::documentTextValue(doc, key, &found), !found) && doc.objects().size() == 1);
    CHECK(doc.redo() && dn::documentTextValue(doc, key) == "{\"state\":\"draft\"}");
    CHECK(doc.redo() && doc.objects().size() == 2);
    CHECK(doc.redo() && dn::documentTextValue(doc, key) == "{\"state\":\"confirmed\"}");
    // inside an open step (a command running) it joins that step
    doc.beginUndo("Move");
    addLine(doc, 9);
    doc.changeDocumentText(key, "{\"state\":\"building\"}", "Storyboard: building");
    doc.endUndo();
    CHECK(doc.undoName() == "Move");
    CHECK(doc.undo() && doc.objects().size() == 2 && dn::documentTextValue(doc, key) == "{\"state\":\"confirmed\"}");
}

TEST(batch39x3_model_put_back_to_a_frame)
{
    dn::Document doc;
    doc.beginUndo("frame 1");
    const dn::ObjectId a = addLine(doc, 0);
    const dn::ObjectId b = addLine(doc, 5);
    doc.endUndo();
    const dn::Objects afterFrame1 = doc.objects();
    // frame 2: one more, one changed, one deleted
    doc.beginUndo("frame 2");
    addLine(doc, 20);
    const ON_LineCurve moved(ON_3dPoint(0, 0, 4), ON_3dPoint(0, 10, 4));
    CHECK(doc.replace(a, moved));
    doc.remove(b);
    doc.endUndo();
    CHECK(doc.objects().size() == 2);
    const size_t steps = doc.undoCount();
    doc.beginUndo("Storyboard: build up to frame 2");
    const int n = rewindObjects(doc, afterFrame1);
    doc.endUndo();
    CHECK(n == 3);  // the new one gone, the changed one and the deleted one back
    CHECK(doc.undoCount() == steps + 1);
    CHECK(doc.objects().size() == 2 && doc.find(a) && doc.find(b));
    for (const dn::Object& o : afterFrame1) CHECK(doc.find(o.id) && sameObject(*doc.find(o.id), o));
    // already there: nothing changes
    CHECK(rewindObjects(doc, afterFrame1) == 0);
    // one undo takes it back to frame 2's model
    CHECK(doc.undo() && doc.objects().size() == 2 && !doc.find(b) && doc.find(a) && !sameObject(*doc.find(a), afterFrame1[0]));
}

TEST(batch39x3_which_frame_to_go_back_to)
{
    Board b = threeFrames();
    CHECK(rewindFrame(b, 2) == Board::kNotRewound);  // nothing built
    for (Frame& f : b.frames) f.built = true;
    CHECK(rewindFrame(b, 2) == Board::kNotRewound);  // all built and current
    markChanged(b, 1, "changed frame 2's sentence");
    CHECK(b.frames[1].stale && b.frames[2].stale && !b.frames[0].stale);
    CHECK(rewindFrame(b, 1) == 0);   // rebuild from frame 2: back to frame 1's model
    CHECK(rewindFrame(b, -1) == 0);  // confirm: the same
    markChanged(b, 0, "moved a point of l1 in frame 1");
    CHECK(rewindFrame(b, 0) == -1);  // from frame 1: before the first frame
    // a frame changed that was never built, and nothing built after it: nothing to take back
    Board c = threeFrames();
    c.frames[0].built = true;
    markChanged(c, 1, "added a point");
    CHECK(rewindFrame(c, 2) == Board::kNotRewound);
}

TEST(batch39x3_rewound_reads_back)
{
    Board b = threeFrames();
    b.rewoundTo = 0;
    b.rewoundObjects = 3;
    const auto v = dn::json::parse(dn::json::write(boardJson(b)));
    CHECK(v.has_value());
    const auto r = readBoard(*v, nullptr);
    CHECK(r && r->rewoundTo == 0 && r->rewoundObjects == 3);
    b.rewoundTo = Board::kNotRewound;
    const auto w = readBoard(*dn::json::parse(dn::json::write(boardJson(b))), nullptr);
    CHECK(w && w->rewoundTo == Board::kNotRewound && !boardJson(b).get("rewound_to"));
}
