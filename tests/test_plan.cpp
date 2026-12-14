// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 31A (docs/commands/ai_native_plan_check.md): MCP's plan in the core: the document's copy put back
// (Document::restoreFrom), a plan's undo steps merged into one (mergeUndoSince), an expect checked
// (planExpectMismatches) and "$N" references to earlier calls' new objects (planResolveReferences).
#include <string>

#include "core/Document.h"
#include "core/PlanExpect.h"
#include "testing.h"

namespace {

dn::ObjectId addLine(dn::Document& doc, double x)
{
    doc.beginUndo("Line");
    const dn::ObjectId id = doc.add(ON_LineCurve(ON_3dPoint(x, 0, 0), ON_3dPoint(x + 10, 0, 0)));
    doc.endUndo();
    return id;
}

bool has(const std::vector<std::string>& lines, const char* part)
{
    for (const std::string& l : lines)
        if (l.find(part) != std::string::npos) return true;
    return false;
}

dn::json::Value parsed(const char* text) { return *dn::json::parse(text); }

dn::PlanStepFacts boxFacts(double x, double y, double z)
{
    dn::PlanStepFacts f;
    f.made = 1;
    dn::PlanObjectFacts o;
    o.id = 7;
    o.kind = "Brep";
    o.hasBox = true;
    o.max[0] = x, o.max[1] = y, o.max[2] = z;
    o.closed = true;
    o.valid = true;
    o.volume = x * y * z;
    f.targets.push_back(o);
    return f;
}

}  // namespace

// Row 1 and decision 2: a preview runs on the model and the copy is put back: the objects, the next id, the selection,
// the undo and redo history as they were.
TEST(plan_restore_puts_everything_back)
{
    dn::Document doc;
    int told = 0;
    doc.setChangedCallback([&] { ++told; });
    const dn::ObjectId a = addLine(doc, 0);
    const dn::ObjectId b = addLine(doc, 20);
    doc.undo();  // one step to redo
    doc.setSelection({a});
    const dn::Document copy = doc;
    const dn::ObjectId next = doc.nextObjectId();
    const size_t undo = doc.undoCount();

    const dn::ObjectId c = addLine(doc, 40);
    const dn::ObjectId d = addLine(doc, 60);
    doc.setSelection({c, d});
    CHECK(doc.objects().size() == 3 && doc.redoName().empty());

    const int before = told;
    const unsigned long changes = doc.changeCount();
    doc.restoreFrom(copy);
    CHECK(doc.objects().size() == 1 && doc.find(a) && !doc.find(c) && !doc.find(d));
    CHECK(doc.nextObjectId() == next);  // the preview's ids are the ones a run makes next
    CHECK(doc.undoCount() == undo && doc.redoName() == "Line");
    CHECK(doc.selected().size() == 1 && doc.isSelected(a));
    CHECK(told == before + 1);              // the window is told once
    CHECK(doc.changeCount() > changes);     // and the counter only goes up
    CHECK(doc.redo() && doc.find(b));       // the redo history is the one from before
    // The same calls again make the same ids.
    doc.undo();
    CHECK(addLine(doc, 40) == c);
}

// Rows 2 and 3: a run's steps become one undo step; one undo takes the whole plan back.
TEST(plan_run_is_one_undo_step)
{
    dn::Document doc;
    addLine(doc, 0);
    const size_t mark = doc.undoCount();
    addLine(doc, 10);
    addLine(doc, 20);
    addLine(doc, 30);
    doc.mergeUndoSince(mark, "[AI] plan: Line, Line, Line");
    CHECK(doc.undoCount() == mark + 1 && doc.undoName() == "[AI] plan: Line, Line, Line");
    CHECK(doc.undo() && doc.objects().size() == 1);
    CHECK(doc.redo() && doc.objects().size() == 4);
    // A failed run: the copy from the start is put back, nothing to undo.
    const dn::Document copy = doc;
    addLine(doc, 40);
    addLine(doc, 50);
    doc.restoreFrom(copy);
    CHECK(doc.objects().size() == 4 && doc.undoName() == "[AI] plan: Line, Line, Line");
}

// Row 4: an expect checked against what a call did.
TEST(plan_expect_mismatches)
{
    const dn::PlanStepFacts box = boxFacts(40, 20, 6);
    CHECK(dn::planExpectMismatches(parsed(R"({"new": 1, "kind": "brep", "closed": true, "size": [40, 20, 6], "tol": 0.01})"), box).empty());
    CHECK(dn::planExpectMismatches(parsed(R"({"min": [0, 0, 0], "max": [40, 20, 6], "volume": 4800, "valid": true})"), box).empty());

    const auto off = dn::planExpectMismatches(parsed(R"({"new": 2, "size": [40, 20, 5]})"), box);
    CHECK(off.size() == 2 && has(off, "new: 1, wanted 2") && has(off, "size: 40 x 20 x 6, wanted 40 x 20 x 5 (tol 0.01)"));
    CHECK(dn::planExpectMismatches(parsed(R"({"size": [40, 20, 5.5], "tol": 0.6})"), box).empty());
    CHECK(has(dn::planExpectMismatches(parsed(R"({"kind": "Mesh"})"), box), "id 7 is Brep, wanted Mesh"));
    CHECK(has(dn::planExpectMismatches(parsed(R"({"closed": false})"), box), "id 7 is closed, wanted not closed"));
    CHECK(has(dn::planExpectMismatches(parsed(R"({"volume": 5000})"), box), "volume: 4800, wanted 5000"));
    CHECK(dn::planExpectMismatches(parsed(R"({"volume": 4803})"), box).empty());  // within 0.1%
    CHECK(has(dn::planExpectMismatches(parsed(R"({"colour": "red"})"), box), "unknown expect field 'colour'"));
    CHECK(has(dn::planExpectMismatches(parsed(R"({"size": [1, 2]})"), box), "three numbers"));

    // Nothing made: what is there to check is said.
    dn::PlanStepFacts none;
    CHECK(has(dn::planExpectMismatches(parsed(R"({"closed": true})"), none), "no object to check"));
    CHECK(dn::planExpectMismatches(parsed(R"({"new": 0, "removed": 0})"), none).empty());
    // An open curve: no volume to tell.
    dn::PlanStepFacts curve = boxFacts(10, 0, 0);
    curve.targets[0].kind = "NurbsCurve";
    curve.targets[0].volume.reset();
    curve.targets[0].closed = false;
    CHECK(has(dn::planExpectMismatches(parsed(R"({"volume": 1})"), curve), "has no volume"));
    // Two objects: the box round both.
    dn::PlanStepFacts two = boxFacts(10, 10, 10);
    two.made = 2;
    dn::PlanObjectFacts other = two.targets[0];
    other.id = 8;
    other.min[0] = 20, other.max[0] = 30;
    two.targets.push_back(other);
    CHECK(dn::planExpectMismatches(parsed(R"({"new": 2, "size": [30, 10, 10], "volume": 2000})"), two).empty());
}

TEST(plan_references_to_earlier_calls)
{
    CHECK(dn::planIdReference("$2") == std::make_pair(2, 0));
    CHECK(dn::planIdReference("$2.1") == std::make_pair(2, 1));
    CHECK(!dn::planIdReference("$0") && !dn::planIdReference("$") && !dn::planIdReference("$2x") && !dn::planIdReference("2") &&
          !dn::planIdReference("$2.") && !dn::planIdReference("a$2"));

    const std::vector<std::vector<long long>> made = {{5}, {}, {7, 8}};
    std::string why;
    const dn::json::Value args = dn::planResolveReferences(parsed(R"({"ids": ["$1", "$3.1", 4], "object": {"id": "$3"}, "mode": "set"})"), made, &why);
    CHECK(why.empty());
    CHECK(dn::json::write(args) == R"({"ids":[5,8,4],"object":{"id":7},"mode":"set"})");
    // In typed text: the words that are references.
    const dn::json::Value cmd = dn::planResolveReferences(parsed(R"({"command": "SelID $1 $3.1\nMove 0,0,0 0,0,$1x"})"), made, &why);
    CHECK(why.empty() && cmd.str("command") == "SelID 5 8\nMove 0,0,0 0,0,$1x");
    // A call that made nothing, or has not run.
    dn::planResolveReferences(parsed(R"({"ids": ["$2"]})"), made, &why);
    CHECK(why.find("call 2 made 0 new objects") != std::string::npos);
    why.clear();
    dn::planResolveReferences(parsed(R"({"id": "$4"})"), made, &why);
    CHECK(why.find("call 4 has not run") != std::string::npos);
}
