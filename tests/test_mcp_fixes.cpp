// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// 修正 2026-11-19 (an AI building through MCP, docs/commands/mcp.md): macro words keep Chinese names whole whatever the
// locale; -Layer makes layers and sets their colour, current, on and lock from the command line.
#include <clocale>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"
#include "testing.h"

TEST(macro_words_keep_chinese_whole)
{
    // In a UTF-8 locale macOS's isspace takes the byte 0xA0 (格 is E6 A0 BC) for a space; the words must not split there.
    const std::string before = std::setlocale(LC_CTYPE, nullptr);
    std::setlocale(LC_CTYPE, "en_US.UTF-8");
    const auto w = dn::macroWords("ChangeLayer New 格栅表皮");
    std::setlocale(LC_CTYPE, before.c_str());
    CHECK(w.size() == 3 && w[2] == "格栅表皮");
    const auto q = dn::macroWords("-Layer New \"两 个词\" Enter");
    CHECK(q.size() == 4 && q[2] == "两 个词");
}

TEST(dash_layer_new_colour_current_on_lock)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const size_t before = doc.layers().size();
    run.start("-Layer", "New 格栅表皮 灰 Color 格栅表皮 #1f6feb New 玻璃 0,160,200 Current 玻璃 Lock 格栅表皮");
    CHECK(run.active());
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(doc.layers().size() == before + 2);
    int grid = -1, glass = -1;
    for (int i = 0; i < int(doc.layers().size()); ++i) {
        if (doc.layers()[size_t(i)].name == "格栅表皮") grid = i;
        if (doc.layers()[size_t(i)].name == "玻璃") glass = i;
    }
    CHECK(grid >= 0 && glass >= 0);
    if (grid >= 0 && glass >= 0) {
        const ON_Color g = doc.layers()[size_t(grid)].color, b = doc.layers()[size_t(glass)].color;
        CHECK(g.Red() == 0x1f && g.Green() == 0x6f && g.Blue() == 0xeb);  // the colour given after Color wins over 灰
        CHECK(b.Red() == 0 && b.Green() == 160 && b.Blue() == 200);
        CHECK(doc.currentLayer() == glass);
        CHECK(doc.layers()[size_t(grid)].locked);
    }
    // Typed word by word (as a macro gives them), Off on another layer, a wrong colour said and asked again.
    run.start("-Layer");
    for (const char* w : {"Color", "玻璃", "notacolour"}) run.typed(w);
    CHECK(run.active());
    for (const char* w : {"Off", "格栅表皮"}) run.typed(w);
    run.input(dn::Input::enter());
    CHECK(!run.active() && grid >= 0 && !doc.layers()[size_t(grid)].visible);
}
