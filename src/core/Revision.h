// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60C (docs/commands/batch60_ai_reliability.md): the document's revision. Every change to the document, made by
// an AI client or by the user, takes the revision up by one: an undo step kept, an undo, a redo, steps taken back, a
// new or opened file. MCP's reading tools say the revision they read; its changing tools take expected_revision and
// refuse when the document has moved on, saying what changed since ("after revision 41 the user made 1 change: Move
// (3 objects)").
//
// The number names the document's content: two equal revisions are the same content. A plan or batch that fails (or
// a dry run) puts the document back as it was and its revision back with it, so a client's expected_revision still
// holds afterwards; the numbers it used meanwhile are never given again (the next change takes the highest one so far
// plus one).
//
// Card 60A builds on this: Document::revision() is the number, Document::revisions() the log (since(n): what changed
// after n), Document::bumpRevision() the one way to count a change made outside an undo step.
#pragma once

#include <deque>
#include <string>
#include <vector>

namespace dn {

struct RevisionChange {
    unsigned long revision = 0;  // the revision this change made
    std::string what;            // the undo step's name ("Move", "[AI] plan: Box, Move", "undo Move" ...)
    int objects = 0;             // how many objects it touched
    bool byAi = false;           // made while an AI client was working the window
};

class RevisionLog {
public:
    unsigned long current() const { return m_revision; }
    // Card 60A: the number the next change will take (faces made in a step are named after it).
    unsigned long next() const { return m_top + 1; }
    // One change more: the revision is the highest so far plus one.
    void bump(std::string what, int objects, bool byAi);
    // The document put back to what it was at `revision` (a failed plan, a dry run): the revision is that again and the
    // changes made after it are forgotten; the highest number so far is kept, so none is given twice.
    void restore(unsigned long revision);
    // The changes made after `revision`, oldest first. `complete` false when the oldest of them is no longer kept.
    std::vector<RevisionChange> since(unsigned long revision, bool* complete = nullptr) const;

    static constexpr size_t kKept = 256;  // the newest changes kept

private:
    unsigned long m_revision = 0;
    unsigned long m_top = 0;
    std::deque<RevisionChange> m_log;
};

// What changed between `since` and `now`, in plain words for an AI client: "after revision 41 the user made 2 changes
// (Move: 3 objects, Delete: 1 object) and the AI 1 (Box: 1 object)". `since` above `now`: that revision was never
// this document's (taken back, or from another file).
std::string revisionChangesText(const RevisionLog& log, unsigned long since);

}  // namespace dn
