// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Interface languages (docs/commands/languages.md): dn::tr, its placeholders and fallback, and the Language command.
#include <map>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Tr.h"
#include "testing.h"

namespace {

// A small table standing in for the window's (a sentence missing from it shows in English).
void chinese()
{
    static const std::map<std::string, std::string> table = {
        {"Start of line", "直线起点"},
        {"End of line", "直线终点"},
        {"%1 of %2", "%2 中的 %1"},
    };
    dn::setTranslator([](const char* s) {
        const auto it = table.find(s);
        return it == table.end() ? std::string() : it->second;
    });
}
void english() { dn::setTranslator(nullptr); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
};

}  // namespace

TEST(tr_placeholders_and_fallback)
{
    english();
    CHECK(dn::tr("Start of line") == "Start of line");
    CHECK(dn::tr("%1 of %2", 3, std::string("five")) == "3 of five");
    chinese();
    CHECK(dn::tr("Start of line") == "直线起点");
    // The translation puts the placeholders where its language wants them.
    CHECK(dn::tr("%1 of %2", 3, "five") == "five 中的 3");
    // No translation: the English source (row 6).
    CHECK(dn::tr("Not in the table") == "Not in the table");
    CHECK(dn::tr("Radius <%1>", "5.00") == "Radius <5.00>");
    english();
}

TEST(line_prompt_translated_command_name_not)
{
    // Row 3: in Chinese, Line is typed by its English name and asks in Chinese.
    chinese();
    Session s;
    s.run.typed("Line");
    CHECK(s.run.prompt().text == "直线起点");
    // Its options keep their English names (what is typed).
    bool both = false;
    for (const auto& o : s.run.prompt().options) both = both || o.name == "BothSides";
    CHECK(both);
    s.run.typed("0,0,0");
    CHECK(s.run.prompt().text == "直线终点");
    s.run.typed("10,0,0");
    english();
    CHECK(s.doc.objects().size() == 1);
}

TEST(macro_same_in_both_languages)
{
    // Row 4: `_Line 0,0,0 10,0,0` gives the same line in either language.
    auto draw = [] {
        Session s;
        s.run.typed("_Line");
        s.run.typed("0,0,0");
        s.run.typed("10,0,0");
        const auto* c = s.doc.objects().size() == 1 ? ON_Curve::Cast(s.doc.objects()[0].geometry.get()) : nullptr;
        return c ? c->PointAtEnd() - c->PointAtStart() : ON_3dVector::UnsetVector;
    };
    english();
    const ON_3dVector en = draw();
    chinese();
    const ON_3dVector zh = draw();
    english();
    CHECK(en == ON_3dVector(10, 0, 0));
    CHECK(zh == en);
}

TEST(language_command)
{
    english();
    Session s;
    s.run.typed("Language");
    CHECK(s.run.prompt().text.find("Interface language") == 0);
    s.run.typed("Chinese");
    CHECK(dn::languageStore().chosen() == "zh_CN");
    CHECK(s.said.find("Restart Sophicfire") != std::string::npos);
    // A unique beginning will do; typed straight after the name too.
    s.run.start("Language", "e");
    CHECK(dn::languageStore().chosen() == "en");
    s.said.clear();
    s.run.typed("Language");
    s.run.typed("Klingon");
    CHECK(s.said.find("Unknown language") != std::string::npos);
    s.run.typed("English");
    CHECK(dn::languageStore().chosen() == "en");
}
