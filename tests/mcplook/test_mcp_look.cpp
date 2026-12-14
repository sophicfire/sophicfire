// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39M2a (docs/commands/batch39_plan.md): what MCP's bridge says a call changed besides the model (McpLook.h). Before
// it, ZoomExtents, Shaded, SelNone, Notes or Options answered only "objects: none new, changed or removed" (the command
// sweep's classes reply_says_nothing and window_not_said).
#include <cstdio>
#include <string>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "McpLook.h"
#include "testing.h"

namespace {

QJsonObject J(const char* text) { return QJsonDocument::fromJson(QByteArray(text)).object(); }

bool any(const QStringList& lines, const QString& part)
{
    for (const QString& l : lines)
        if (l.contains(part)) return true;
    return false;
}

void show(const dnmcp::look::Changes& c)
{
    for (const QString& l : c.screen + c.windows) std::printf("    %s\n", qPrintable(l));
}

// Four viewports as the window gives them: Top, Front and Right parallel, Perspective.
const char* kBefore = R"({"selected": 7, "points": 0, "subd_parts": 0, "parts": 0, "active": "Perspective",
  "viewports": [
    {"title": "Top", "shown": true, "mode": "Wireframe", "perspective": false, "direction": [0, 0, -1], "centre": [0, 0, 0], "pixels_per_unit": 4},
    {"title": "Front", "shown": true, "mode": "Wireframe", "perspective": false, "direction": [0, 1, 0], "centre": [0, 0, 0], "pixels_per_unit": 4},
    {"title": "Right", "shown": true, "mode": "Wireframe", "perspective": false, "direction": [-1, 0, 0], "centre": [0, 0, 0], "pixels_per_unit": 4},
    {"title": "Perspective", "shown": true, "mode": "Shaded", "perspective": true, "direction": [-0.57735, 0.57735, -0.57735],
     "eye": [100, -100, 100], "target": [0, 0, 0], "distance": 173.205, "lens": 50}],
  "panel": "Layers", "panel_shown": true, "windows": []})";

}  // namespace

TEST(look_nothing_changed)
{
    const auto c = dnmcp::look::changes(J(kBefore), J(kBefore));
    CHECK(c.screen.isEmpty());
    CHECK(c.windows.isEmpty());
    CHECK(dnmcp::look::isLookLine(dnmcp::look::nothingChangedLine()));
}

TEST(look_camera_and_display_mode)  // reply_says_nothing: ZoomExtents, NortheastView, Shaded ...
{
    QJsonObject after = J(kBefore);
    QJsonArray vps = after.value("viewports").toArray();
    QJsonObject top = vps[0].toObject();
    top["mode"] = "Shaded";
    top["pixels_per_unit"] = 8;
    top["centre"] = QJsonArray{5, 5, 0};
    vps[0] = top;
    QJsonObject persp = vps[3].toObject();
    persp["eye"] = QJsonArray{200, 200, 200};
    persp["direction"] = QJsonArray{-0.57735, -0.57735, -0.57735};
    persp["distance"] = 346.41;
    vps[3] = persp;
    after["viewports"] = vps;
    const auto c = dnmcp::look::changes(J(kBefore), after);
    show(c);
    CHECK(any(c.screen, "display Top: Wireframe -> Shaded"));
    CHECK(any(c.screen, "view Top: zoomed in 2.0x (4 -> 8 pixels a unit), centre 0,0,0 -> 5,5,0"));
    CHECK(any(c.screen, "view Perspective: turned 71° (now looking along -0.57735,-0.57735,-0.57735)"));
    CHECK(any(c.screen, "2.0x farther"));
    CHECK(!any(c.screen, "view Front"));
    CHECK(c.windows.isEmpty());
    for (const QString& l : c.screen) CHECK(dnmcp::look::isLookLine(l));
}

TEST(look_renamed_viewport)  // NortheastView renames Perspective to Northeast: its camera still compared
{
    QJsonObject after = J(kBefore);
    QJsonArray vps = after.value("viewports").toArray();
    QJsonObject persp = vps[3].toObject();
    persp["title"] = "Northeast";
    persp["direction"] = QJsonArray{-0.57735, -0.57735, -0.57735};
    vps[3] = persp;
    after["viewports"] = vps;
    after["active"] = "Northeast";
    const auto c = dnmcp::look::changes(J(kBefore), after);
    show(c);
    CHECK(any(c.screen, "view Northeast (was Perspective): turned 71°"));
    CHECK(any(c.screen, "active viewport: Perspective -> Northeast"));
}

TEST(look_viewports_selection_panel)  // OneView, SelNone, Notes ...
{
    QJsonObject after = J(kBefore);
    QJsonArray vps = after.value("viewports").toArray();
    for (int i = 0; i < 3; ++i) {
        QJsonObject v = vps[i].toObject();
        v["shown"] = false;
        vps[i] = v;
    }
    after["viewports"] = vps;
    after["selected"] = 0;
    after["subd_parts"] = 4;
    after["panel"] = "Notes";
    const auto c = dnmcp::look::changes(J(kBefore), after);
    show(c);
    CHECK(any(c.screen, "viewports shown: Top, Front, Right, Perspective -> Perspective"));
    CHECK(any(c.screen, "selection: 7 objects selected -> 4 SubD parts"));
    CHECK(any(c.screen, "panel: Notes shown in the side panel (was Layers)"));
    after["panel_shown"] = false;
    CHECK(any(dnmcp::look::changes(J(kBefore), after).screen, "panel: the side panel is hidden (it was at Layers)"));
}

TEST(look_windows_named_with_how_to_work_them)  // window_not_said: Options, DocumentProperties, CommandHistory ...
{
    QJsonObject after = J(kBefore);
    after["windows"] = QJsonArray{QJsonObject{{"title", "Settings"}, {"modal", false}}, QJsonObject{{"title", "Text Object"}, {"modal", true}}};
    const auto c = dnmcp::look::changes(J(kBefore), after);
    show(c);
    CHECK(c.screen.isEmpty());
    CHECK(c.windows.size() == 2);
    CHECK(any(c.windows, "window opened: \"Settings\" (it stays open"));
    CHECK(any(c.windows, "press Close, or OK / Cancel, to close it"));
    CHECK(any(c.windows, "window opened: \"Text Object\" (it waits for an answer"));
    const auto back = dnmcp::look::changes(after, J(kBefore));
    CHECK(any(back.windows, "window closed: \"Settings\""));
    for (const QString& l : c.windows + back.windows) CHECK(dnmcp::look::isLookLine(l));
}

TEST(look_old_window_without_look)  // an older Sophicfire answers no `look`: nothing is said, nothing breaks
{
    CHECK(dnmcp::look::changes(QJsonObject(), J(kBefore)).screen.isEmpty());
    CHECK(dnmcp::look::changes(J(kBefore), QJsonObject()).windows.isEmpty());
    CHECK(!dnmcp::look::isLookLine("objects: none new, changed or removed"));
    CHECK(!dnmcp::look::isLookLine("Zebra on for 1 object."));
}

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    int n = 0;
    for (auto& [name, fn] : testing::tests()) {
        if (argc > 1 && name.find(argv[1]) == std::string::npos) continue;
        std::printf("---- %s\n", name.c_str());
        const int before = testing::failed;
        fn();
        ++n;
        std::printf("%s %s\n", testing::failed == before ? "ok  " : "FAIL", name.c_str());
    }
    std::printf("%d tests, %d checks, %d failed\n", n, testing::checks, testing::failed);
    return testing::failed ? 1 : 0;
}

// Card 77N: NodeSet edits the node graph, no object: the answer said "nothing changed".
TEST(look_node_graph_77n)
{
    QJsonObject before = J(kBefore);
    const QJsonObject after = [&] {
        QJsonObject o = before;
        o["nodes"] = J(R"({"1": ["crv.circle", "aa"], "3": ["xf.move", "bb"]})");
        o["node_links"] = QJsonDocument::fromJson(R"(["1.Curve -> 3.Geometry"])").array();
        return o;
    }();
    auto c = dnmcp::look::changes(before, after);  // the editor just made
    show(c);
    CHECK(c.screen.size() == 1 && any(c.screen, "nodes 1 (crv.circle), 3 (xf.move) added") && any(c.screen, "link 1.Curve -> 3.Geometry made"));
    CHECK(dnmcp::look::isLookLine(c.screen.value(0)));
    QJsonObject later = after;
    later["nodes"] = J(R"({"1": ["crv.circle", "cc"]})");
    later["node_links"] = QJsonArray();
    c = dnmcp::look::changes(after, later);
    show(c);
    CHECK(any(c.screen, "node 1 (crv.circle) changed") && any(c.screen, "node 3 (xf.move) removed") && any(c.screen, "-> 3.Geometry cut"));
    CHECK(dnmcp::look::changes(after, after).screen.isEmpty());
}
