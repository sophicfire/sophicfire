// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60C (docs/commands/batch60_ai_reliability.md "60C 原子批量、版本号和严格的参数"): the document's revision
// (core/Revision.h). Every change takes it up by one (an undo step kept, undo, redo, steps taken back, a new file);
// a copy put back (a failed plan or batch, a dry run) puts the revision back with the content, and the numbers used
// meanwhile are never given again; what changed after a revision is said in plain words, the user's and the AI's apart.
#include <string>

#include "core/Document.h"
#include "core/Revision.h"
#include "testing.h"

namespace {

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

dn::ObjectId addPoint(dn::Document& doc, const char* step, double x)
{
    doc.beginUndo(step);
    const dn::ObjectId id = doc.add(ON_Point(ON_3dPoint(x, 0, 0)));
    doc.endUndo();
    return id;
}

}  // namespace

TEST(batch_60c_revision_counts_changes)
{
    dn::Document doc;
    const unsigned long r0 = doc.revision();
    addPoint(doc, "Point", 1);
    CHECK(doc.revision() == r0 + 1);
    // A step that changed nothing is no change.
    doc.beginUndo("Nothing");
    doc.endUndo();
    CHECK(doc.revision() == r0 + 1);
    // Undo and redo are changes too (the content is not what was read before them).
    CHECK(doc.undo());
    CHECK(doc.revision() == r0 + 2);
    CHECK(doc.redo());
    CHECK(doc.revision() == r0 + 3);
    // Steps taken back (a BlockEdit given up, a script that failed) are one change.
    const size_t mark = doc.undoCount();
    addPoint(doc, "Point", 2);
    addPoint(doc, "Point", 3);
    const unsigned long r5 = doc.revision();
    CHECK(r5 == r0 + 5);
    doc.rollbackUndoSince(mark);
    CHECK(doc.revision() == r5 + 1);
    CHECK(doc.objects().size() == 1);
    // Merging steps into one (a plan kept) changes nothing in the model: no change.
    const size_t mark2 = doc.undoCount();
    addPoint(doc, "Point", 4);
    addPoint(doc, "Move", 5);
    const unsigned long r8 = doc.revision();
    doc.mergeUndoSince(mark2, "[AI] batch: Point, Move");
    CHECK(doc.revision() == r8);
}

TEST(batch_60c_restore_puts_revision_back)
{
    // A failed batch (or a dry run): the copy put back brings its revision back; the next change gets a new number,
    // above every number used meanwhile, so two equal revisions always mean the same content.
    dn::Document doc;
    addPoint(doc, "Point", 1);
    const unsigned long before = doc.revision();
    const size_t undoBefore = doc.undoCount();
    dn::Document copy = doc;
    addPoint(doc, "Box", 2);
    addPoint(doc, "Move", 3);
    addPoint(doc, "Fillet", 4);
    const unsigned long during = doc.revision();
    CHECK(during == before + 3);
    doc.restoreFrom(copy);
    CHECK(doc.revision() == before);
    CHECK(doc.undoCount() == undoBefore);
    CHECK(doc.objects().size() == 1);
    // Nothing changed since `before`, as far as the log tells.
    CHECK(doc.revisions().since(before).empty());
    CHECK(has(dn::revisionChangesText(doc.revisions(), before), "nothing changed"));
    // A revision seen only inside the batch is not this document's now.
    CHECK(has(dn::revisionChangesText(doc.revisions(), during), "not this document's now"));
    addPoint(doc, "Point", 5);
    CHECK(doc.revision() == during + 1);
}

TEST(batch_60c_who_changed_what)
{
    dn::Document doc;
    bool ai = false;
    doc.setChangeByAi([&] { return ai; });
    addPoint(doc, "Point", 1);
    const unsigned long seen = doc.revision();  // what the AI client read
    // The user moves three objects in one step, then deletes one; the AI makes a box.
    doc.beginUndo("Move");
    for (int i = 0; i < 3; ++i) doc.add(ON_Point(ON_3dPoint(10 + i, 0, 0)));
    doc.endUndo();
    doc.beginUndo("Delete");
    doc.remove(doc.objects().front().id);
    doc.endUndo();
    ai = true;
    addPoint(doc, "Box", 9);
    const auto changes = doc.revisions().since(seen);
    CHECK(changes.size() == 3);
    CHECK(changes.size() == 3 && changes[0].what == "Move" && changes[0].objects == 3 && !changes[0].byAi);
    CHECK(changes.size() == 3 && changes[2].byAi);
    const std::string text = dn::revisionChangesText(doc.revisions(), seen);
    CHECK(has(text, "after revision " + std::to_string(seen)));
    CHECK(has(text, "the user made 2 changes (Move: 3 objects, Delete: 1 object)"));
    CHECK(has(text, "AI clients made 1 change (Box: 1 object)"));
    // restoreFrom keeps who is asked (the window's callback), as it keeps who is told.
    dn::Document copy = doc;
    doc.restoreFrom(copy);
    ai = false;
    addPoint(doc, "Line", 3);
    CHECK(!doc.revisions().since(doc.revision() - 1).back().byAi);
}

TEST(batch_60c_log_is_bounded)
{
    dn::RevisionLog log;
    for (size_t i = 0; i < dn::RevisionLog::kKept + 40; ++i) log.bump("Move", 1, false);
    bool complete = true;
    const auto all = log.since(0, &complete);
    CHECK(all.size() == dn::RevisionLog::kKept);
    CHECK(!complete);
    CHECK(has(dn::revisionChangesText(log, 0), "older changes are no longer kept"));
    CHECK(has(dn::revisionChangesText(log, 0), "Move x" + std::to_string(dn::RevisionLog::kKept)));
    bool recent = false;
    CHECK(log.since(log.current() - 2, &recent).size() == 2);
    CHECK(recent);
}

TEST(batch_60c_new_file_is_a_change)
{
    dn::Document doc;
    addPoint(doc, "Point", 1);
    const unsigned long r = doc.revision();
    doc.reset({}, 0);
    CHECK(doc.revision() == r + 1);
    CHECK(has(dn::revisionChangesText(doc.revisions(), r), "a new or opened file"));
}
