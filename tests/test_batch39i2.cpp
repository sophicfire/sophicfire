// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39I2 (docs/commands/callout.md §9): the Callouts panel's core side. Numbers: a new document starts at 1, a new
// callout gets one past the highest there (so the command line, the panel and the viewports agree with the list), never
// one a callout has, an undone add gives its number back, a file's stale "next" past deleted callouts is not kept. The
// Callout command takes Kind at its text step too (the panel's kind buttons, the prompt's Kind), and other text there
// is the callout's.
#include <set>
#include <string>

#include "core/Callouts.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Session39i2 {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session39i2()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    bool saidNumber(int n) const
    {
        const std::string want = "Callout " + std::to_string(n) + " (";
        for (const std::string& s : said)
            if (s.rfind(want, 0) == 0) return true;
        return false;
    }
};

void removeNumber(dn::Document& doc, int n)
{
    dn::CalloutSet set = doc.callouts();
    std::erase_if(set.items, [n](const dn::Callout& c) { return c.number == n; });
    doc.changeCallouts(set, "Callout deleted");
}

}  // namespace

TEST(callout39i2_numbers_follow_the_list)
{
    Session39i2 s;
    CHECK(s.doc.callouts().nextNumber == 1);  // a new document starts at 1
    CHECK(s.line("Callout Scope=Sphere 0,0,0 2 one"));
    CHECK(s.saidNumber(1));
    CHECK(s.line("Callout Scope=Sphere 5,0,0 2 two"));
    CHECK(s.saidNumber(2));
    // The highest deleted: the next one is 2 again, as the list shows 1 only.
    removeNumber(s.doc, 2);
    CHECK(s.line("Callout Scope=Sphere 5,0,0 2 two_again"));
    CHECK(s.saidNumber(2));
    CHECK(s.doc.callouts().find(2) && s.doc.callouts().find(2)->text == "two_again");
    // One in the middle deleted: its number stays free, the new one goes past the highest.
    CHECK(s.line("Callout Scope=Sphere 9,0,0 2 three"));
    removeNumber(s.doc, 2);
    CHECK(s.line("Callout Scope=Sphere 9,0,0 2 four"));
    CHECK(s.saidNumber(4));
    // An undone add gives its number back.
    CHECK(s.doc.undo());
    CHECK(s.line("Callout Scope=Sphere 9,0,0 2 four_again"));
    CHECK(s.saidNumber(4));
    // An empty text still takes a number, and it shows in the list (no hidden ones).
    CHECK(s.line("Callout Scope=Sphere 1,1,1 2 Enter"));
    CHECK(s.saidNumber(5));
    CHECK(s.doc.callouts().find(5) && s.doc.callouts().find(5)->text.empty());
    // Every number said is one the list has, and none twice.
    std::set<int> seen;
    for (const dn::Callout& c : s.doc.callouts().items) CHECK(seen.insert(c.number).second);
    // A new document (reset) starts at 1 again.
    s.doc.reset({}, 0);
    CHECK(s.line("Callout Scope=Sphere 0,0,0 2 fresh"));
    CHECK(s.saidNumber(1));
}

TEST(callout39i2_file_next_is_one_past_the_highest)
{
    dn::CalloutSet set;
    dn::Callout a;
    a.number = 1;
    a.anchor = ON_3dPoint(1, 2, 3);
    dn::Callout b = a;
    b.number = 2;
    set.items = {a, b};
    set.nextNumber = 9;  // a file written after 3 .. 8 were deleted
    const dn::CalloutSet back = dn::calloutsFromText(dn::calloutsText(set), nullptr);
    CHECK(back.items.size() == 2);
    CHECK(back.nextNumber == 3);
    dn::CalloutSet more = back;
    CHECK(more.takeNumber() == 3);
    CHECK(more.nextNumber == 4);
    dn::CalloutSet none;
    CHECK(none.takeNumber() == 1);
}

TEST(callout39i2_kind_at_the_text_step)
{
    Session39i2 s;
    s.run.typed("Callout");
    s.run.typed("Scope=Sphere");
    s.run.input(dn::Input::picked(ON_3dPoint(0, 0, 0)));
    s.run.typed("3");
    CHECK(s.run.active() && s.run.prompt().text.rfind("Callout text", 0) == 0);
    // The prompt offers Kind at the text step.
    bool offered = false;
    for (const auto& o : s.run.prompt().options) offered |= o.name == "Kind" && o.value == "Change";
    CHECK(offered);
    s.run.typed("Kind=Ask");  // the panel's kind button
    CHECK(s.run.active());
    offered = false;
    for (const auto& o : s.run.prompt().options) offered |= o.name == "Kind" && o.value == "Ask";
    CHECK(offered);
    CHECK(s.run.chooseOption(0));  // the prompt's Kind clicked: on to the next kind
    offered = false;
    for (const auto& o : s.run.prompt().options) offered |= o.name == "Kind" && o.value == "Change";
    CHECK(offered);
    s.run.typed("Kind=Keep");
    s.run.typed("kind words stay the text");
    CHECK(!s.run.active());
    CHECK(s.doc.callouts().items.size() == 1);
    if (s.doc.callouts().items.size() == 1) {
        CHECK(s.doc.callouts().items[0].kind == dn::CalloutKind::Keep);
        CHECK(s.doc.callouts().items[0].text == "kind words stay the text");
    }
    // Multi-line text from the panel is kept as typed.
    s.run.typed("Callout");
    s.run.typed("Scope=Sphere");
    s.run.input(dn::Input::picked(ON_3dPoint(5, 0, 0)));
    s.run.typed("2");
    s.run.input(dn::Input::typed("line one\nline two"));
    CHECK(s.doc.callouts().find(2) && s.doc.callouts().find(2)->text == "line one\nline two");
}
