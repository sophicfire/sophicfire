// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Isometric views, OneView, CloseViewport, Zoom1To1, ViewCapture (docs/commands/iso_views_capture.md): the commands'
// side, with the window's part stood in for (the drawing itself is checked in tests/test_viewport.cpp).
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/commands/ViewCaptureCommand.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    std::vector<std::string> ops;
    std::vector<dn::ViewCaptureRequest> captures;
    bool allowClose = true;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setViewActions([this](const std::string& op, double) {
            ops.push_back(op);
            return op != "closeviewport" || allowClose;
        });
        run.setViewCapture([] { return std::pair<int, int>{812, 566}; },
                           [this](const dn::ViewCaptureRequest& r) {
                               captures.push_back(r);
                               return std::string();
                           },
                           nullptr);
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
};
}  // namespace

TEST(iso_1_isometric_default_sw)
{
    Session s;
    s.type({"Isometric"});
    CHECK(s.run.active() && s.run.prompt().options.size() == 4);
    s.type({""});
    CHECK(!s.run.active() && s.ops.size() == 1 && s.ops[0] == "isometric:southwest");
    s.type({"Isometric", "ne"});
    CHECK(s.ops.back() == "isometric:northeast");
}

TEST(iso_2_four_corner_commands)
{
    Session s;
    s.type({"NortheastView", "NorthwestView", "SoutheastView", "Southwestview"});
    CHECK(s.ops == (std::vector<std::string>{"isometric:northeast", "isometric:northwest", "isometric:southeast", "isometric:southwest"}));
    CHECK(s.doc.canUndo() == false);  // views are not undo steps
}

TEST(iso_3_one_view_close_viewport)
{
    Session s;
    s.type({"OneView", "4View"});
    CHECK(s.ops.size() == 2 && s.ops[0] == "oneview" && s.ops[1] == "4view");
    s.allowClose = false;
    s.type({"CloseViewport"});
    CHECK(s.said.find("only viewport open") != std::string::npos);
}

TEST(iso_4_zoom_1_to_1)
{
    Session s;
    s.type({"Zoom1To1"});
    CHECK(s.ops.size() == 1 && s.ops[0] == "zoom1to1");
}

TEST(iso_5_capture_options_and_size)
{
    dn::rememberedCaptureSettings() = {};
    Session s;
    s.type({"ViewCaptureToFile"});
    // Width and Height start at the viewport's size; grid and axes off, background not see-through.
    const auto& o = s.run.prompt().options;
    CHECK(s.run.active() && o.size() == 6 && o[0].value == "812" && o[1].value == "566" && o[2].value == "1" && o[3].value == "No" &&
          o[4].value == "No" && o[5].value == "No");
    s.type({"Width=1920", "Height", "1080", "Scale", "2", "/tmp/never_written_dnurbs_view.png"});
    CHECK(!s.run.active() && s.captures.size() == 1);
    if (!s.captures.empty()) {
        const auto& r = s.captures[0];
        CHECK(r.width == 1920 && r.height == 1080 && r.scale == 2 && !r.clipboard && r.path == "/tmp/never_written_dnurbs_view.png");
        CHECK(!r.grid && !r.axes && !r.transparent);
    }
    CHECK(s.said.find("3840 x 2160") != std::string::npos);
    // Remembered: the next run starts at Scale 2.
    s.type({"ViewCaptureToFile"});
    CHECK(s.run.prompt().options[2].value == "2");
    s.run.input(dn::Input::escape());
    s.type({"ViewCaptureToFile", "Scale", "5"});
    CHECK(s.said.find("1 to 4") != std::string::npos);
    s.run.input(dn::Input::escape());
    s.run.input(dn::Input::escape());
    dn::rememberedCaptureSettings() = {};
}

TEST(iso_6_capture_to_clipboard)
{
    dn::rememberedCaptureSettings() = {};
    Session s;
    s.type({"ViewCaptureToClipboard", "TransparentBackground", "DrawGrid", ""});
    CHECK(!s.run.active() && s.captures.size() == 1 && s.captures[0].clipboard && s.captures[0].transparent && s.captures[0].grid &&
          !s.captures[0].axes && s.captures[0].width == 812);
    CHECK(s.said.find("on the clipboard") != std::string::npos);
    dn::rememberedCaptureSettings() = {};
}

TEST(iso_7_capture_asks_file_name_without_dialog)
{
    dn::rememberedCaptureSettings() = {};
    Session s;
    s.type({"ViewCaptureToFile", ""});
    CHECK(s.run.active() && s.run.prompt().text.find("File name") != std::string::npos && s.captures.empty());
    s.type({"picture.jpg"});
    CHECK(!s.run.active() && s.captures.size() == 1 && s.captures[0].path == "picture.jpg");
}
