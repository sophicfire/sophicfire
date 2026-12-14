// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39M2a (docs/commands/batch39_plan.md): commands say what they did. A command stopped with nothing given (not by
// Escape) says what was missing and how to give it instead of "X: cancelled" alone (the command sweep's class
// cancelled_without_reason); the analysis switches say what they turned off (reply_says_nothing).
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "testing.h"

namespace {

struct Session39m2a {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<std::string> said;
    Session39m2a()
    {
        run.onMessage([this](const std::string& s) { said.push_back(s); });
    }
    // What the runner said while `words` were typed, one line after another.
    std::string type(std::initializer_list<const char*> words)
    {
        said.clear();
        for (const char* w : words) run.typed(w);
        std::string all;
        for (const std::string& s : said) all += s + "\n";
        return all;
    }
};

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

}  // namespace

TEST(m2a_cancel_says_what_was_missing)
{
    Session39m2a s;
    // A selection it waits for (BlockEdit with no block instance selected).
    std::string t = s.type({"BlockEdit", ""});
    CHECK(has(t, "BlockEdit: cancelled"));
    CHECK(has(t, "BlockEdit stopped: nothing was selected at \"Select a block instance to edit\""));
    CHECK(has(t, "the select tool"));
    // A drag it waits for (Lasso): typed points do, through MCP too.
    t = s.type({"Lasso", ""});
    CHECK(has(t, "Lasso stopped: nothing was drawn"));
    CHECK(has(t, "typed (through MCP too), give points and Enter"));
    // A point (BalloonBreak).
    t = s.type({"BalloonBreak", ""});
    CHECK(has(t, "BalloonBreak stopped: nothing was given at"));
    CHECK(has(t, "click=[x,y,z]"));
    // An edge (MoveUntrimmedEdge).
    t = s.type({"MoveUntrimmedEdge", ""});
    CHECK(has(t, "no edge was given"));
    CHECK(has(t, "part={\"id\": ID, \"edge\": i}"));
    // The reason is also what the run's end records (a played file's and MCP's "error: ... was cancelled: <why>").
    CHECK(s.run.lastEnded().cancelled);
    CHECK(has(s.run.lastEnded().message, "no edge was given"));
}

TEST(m2a_escape_stays_quiet)
{
    Session39m2a s;
    s.type({"BlockEdit"});
    s.said.clear();
    s.run.input(dn::Input::escape());
    std::string all;
    for (const std::string& l : s.said) all += l + "\n";
    CHECK(has(all, "BlockEdit: cancelled"));
    CHECK(!has(all, "stopped:"));  // the user (or the AI) cancelled it: nothing to explain
}

TEST(m2a_analysis_off_says_what_it_did)
{
    Session39m2a s;
    CHECK(has(s.type({"ZebraOff"}), "No object had zebra stripes on."));
    CHECK(has(s.type({"PointsOff"}), "No object had its control points on."));
    CHECK(has(s.type({"CurvatureGraphOff"}), "No object had its curvature graph on."));
    CHECK(has(s.type({"EMapOff"}), "No object had EMap on."));
    CHECK(has(s.type({"ShowDirOff"}), "No object had its direction arrows shown."));
    CHECK(has(s.type({"DraftAngleAnalysisOff"}), "No object had draft angle colours on."));
    CHECK(has(s.type({"ThicknessAnalysisOff"}), "No object had thickness colours on."));
    CHECK(has(s.type({"CurvatureAnalysisOff"}), "No object had curvature colours on."));
    s.type({"Box", "0,0,0", "10,10,0", "10"});
    const dn::ObjectId box = s.doc.objects().back().id;
    s.doc.setZebra(box, true);
    s.doc.setPointsOn(box, true);
    CHECK(has(s.type({"ZebraOff"}), "Zebra stripes off on 1 object."));
    CHECK(!s.doc.zebra(box));
    CHECK(has(s.type({"PointsOff"}), "Control points off on 1 object."));
}
