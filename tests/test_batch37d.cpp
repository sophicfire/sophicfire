// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37D (docs/commands/batch37_plan.md): AI modeling, plan and reading reference images. Here the core's side: a
// call's own arguments are not taken as step fields, a plan by levels without a details step is told, the reference
// image's read-out from boxes and the ratios it shares with the model's, a round object's tilt from an ellipse, the
// camera from vanishing points the right way round (and its half-turned twin), and a window command refusing the words
// of a command line. The MCP side is tested live (tests/mcp/test_batch37d_live.py).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/PlanLevels.h"
#include "core/ToolsFiles.h"
#include "core/ViewProportions.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {
bool near37(double a, double b, double tol) { return std::fabs(a - b) <= tol; }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
}  // namespace

// Calls carrying step fields: a key the call's tool takes stays its argument (nodes' params, name_object's name).
TEST(batch37d_call_arguments_kept_apart_from_step_fields)
{
    const auto args = dn::json::parse(R"({"calls": [
        {"tool": "run_command", "command": "Box 0,0,0 10,10,10", "level": "masses", "product": "body", "what": "a box"},
        {"tool": "nodes", "op": "template", "name": "twisting_tower", "params": {"floors": 20}, "level": "masses", "what": "the tower"},
        {"tool": "name_object", "id": "$1", "name": "body"},
        {"tool": "intent", "arguments": {"op": "fillet", "params": {"r": 1}}, "level": "details", "params": {"r": 1}}
    ]})");
    CHECK(args.has_value());
    auto takes = [](const std::string& tool, const std::string& key) {
        if (tool == "nodes") return key == "op" || key == "name" || key == "params";
        if (tool == "name_object") return key == "id" || key == "name";
        if (tool == "run_command") return key == "command";
        return false;
    };
    std::string why;
    const auto plan = dn::readLayeredPlan(*args, &why, takes);
    CHECK(plan.has_value() && plan->layered);
    CHECK(plan->calls.items.size() == 4);
    // The nodes call keeps params and name; it still starts a step (level, what are not nodes' arguments).
    const dn::json::Value& nodes = plan->calls.items[1];
    CHECK(nodes.get("params") && nodes.get("params")->get("floors") && nodes.str("name") == "twisting_tower");
    CHECK(!nodes.get("level") && !nodes.get("what"));
    CHECK(plan->steps.size() == 3);
    // name_object keeps its name.
    CHECK(plan->calls.items[2].str("name") == "body");
    // A call given with arguments: every field beside them is a step field (params there is the step's).
    const dn::json::Value& wrapped = plan->calls.items[3];
    CHECK(!wrapped.get("params") && wrapped.get("arguments") && wrapped.get("arguments")->get("params"));
    CHECK(plan->steps.back().params.size() == 1);
    // Without the tools' arguments known, params is a step field as before.
    const auto old = dn::readLayeredPlan(*args, &why);
    CHECK(old.has_value() && !old->calls.items[1].get("params"));
}

// No details step: told in the notes; a details step that says none is enough.
TEST(batch37d_details_level_kept)
{
    std::string why;
    const auto without = dn::readLayeredPlan(*dn::json::parse(R"({"steps": [
        {"level": "relations", "what": "a vase on one axis"},
        {"level": "masses", "what": "revolve the profile", "name": "vase"},
        {"level": "commands", "what": "InterpCrv, Revolve"}]})"), &why);
    CHECK(without.has_value() && dn::layeredPlanLacksDetails(*without));
    CHECK(has(dn::layeredPlanTable(*without), "no details step"));
    const auto with = dn::readLayeredPlan(*dn::json::parse(R"({"steps": [
        {"level": "relations", "what": "a vase on one axis"},
        {"level": "masses", "what": "revolve the profile", "name": "vase"},
        {"level": "details", "what": "none"},
        {"level": "commands", "what": "InterpCrv, Revolve"}]})"), &why);
    CHECK(with.has_value() && !dn::layeredPlanLacksDetails(*with));
    CHECK(!has(dn::layeredPlanTable(*with), "no details step"));
}

// The reference image's read-out from boxes, and the ratios compared with a model's of the same parts.
TEST(batch37d_image_proportions_from_boxes)
{
    // A lamp in the image: base 100 wide 20 high at the bottom, shade 200 wide 100 high at the top, whole 200 x 400.
    const dn::ViewProportions img = dn::imageProportions({{"shade", 100, 50, 300, 150}, {"base", 150, 430, 250, 450}, {"whole", 100, 50, 300, 450}});
    CHECK(img.whole.shown && near37(img.whole.width(), 200, 1e-9) && near37(img.whole.height(), 400, 1e-9));
    std::string why;
    CHECK(near37(*dn::viewRatio(img, "whole.w/whole.h", &why), 0.5, 1e-9));
    CHECK(near37(*dn::viewRatio(img, "shade.h/whole.h", &why), 0.25, 1e-9));
    CHECK(near37(*dn::viewRatio(img, "base.cy/whole.h", &why), 390.0 / 400, 1e-9));
    CHECK(near37(*dn::viewRatio(img, "gap(shade,base)/whole.h", &why), 280.0 / 400, 1e-9));
    // Without "whole": the union of the boxes.
    const dn::ViewProportions u = dn::imageProportions({{"a", 0, 0, 10, 10}, {"b", 20, 30, 40, 50}});
    CHECK(near37(u.whole.width(), 40, 1e-9) && near37(u.whole.height(), 50, 1e-9));
    // The shared ratios: the whole's and those of the parts the model has too.
    dn::ViewProportions model = img;
    model.parts.erase(model.parts.begin() + 1);  // the model has no base
    const auto shared = dn::sharedRatios(img, model);
    CHECK(shared.size() == 5 && shared[0] == "whole.w/whole.h" && shared[1] == "shade.w/whole.h");
    // Compared: the image's ratio is the wanted one.
    std::vector<std::pair<std::string, double>> wanted;
    for (const auto& e : shared) wanted.emplace_back(e, *dn::viewRatio(img, e, &why));
    for (const auto& c : dn::compareViewRatios(model, wanted, 0.01)) CHECK(c.ok);
}

// A round object's tilt: a horizontal circle seen from 30 degrees above looks half as high as wide.
TEST(batch37d_tilt_from_ellipse)
{
    CHECK(near37(*dn::tiltFromEllipse(200, 100), 30, 1e-9));
    CHECK(near37(*dn::tiltFromEllipse(100, 200), 30, 1e-9));  // either order
    CHECK(near37(*dn::tiltFromEllipse(150, 150), 90, 1e-9));  // from straight above
    CHECK(!dn::tiltFromEllipse(0, 100).has_value());
    // The lamp of the image tasks (im_04): eye [612.9, -980.6, 791.6], the base's rim at z 20, 1155.6 away across: the
    // circle seen from atan(771.6 / 1155.6) = 33.7 degrees, an ellipse of ratio sin(33.7) = 0.555.
    const double seen = std::atan2(791.614 - 20, std::hypot(612.905, 980.648)) * 180 / M_PI;
    CHECK(near37(*dn::tiltFromEllipse(1.0, std::sin(seen * M_PI / 180)), seen, 1e-6));
}

// The camera from three vanishing points the way DNURBS drew the image (im_15's camera): the model's -x runs away to
// the x lines' point; axis -x gives the camera, +x its half-turned twin (the far side).
TEST(batch37d_vanishing_camera_the_right_way_round)
{
    const ON_3dPoint eye(18997.936, -18896.698, 15533.568), target(5000, 3500, 2935.425);
    const double w = 800, h = 578, focal = 50.0 / 12.0 * (std::min(w, h) / 2);  // DNURBS's lens
    ON_3dVector f = target - eye;
    f.Unitize();
    ON_3dVector right = ON_CrossProduct(f, ON_3dVector::ZAxis);
    right.Unitize();
    const ON_3dVector up = ON_CrossProduct(right, f);
    auto vanishing = [&](const ON_3dVector& d) {
        const double z = d * f;
        return ON_2dPoint(w / 2 + focal * (d * right) / z, h / 2 - focal * (d * up) / z);
    };
    const ON_2dPoint vx = vanishing(ON_3dVector(1, 0, 0)), vy = vanishing(ON_3dVector(0, 1, 0)), vz = vanishing(ON_3dVector(0, 0, 1));
    const dn::VanishingCamera c = dn::cameraFromVanishingPoints(vx, vy, w, h, false, w, h, &vz);
    CHECK(c.ok);
    CHECK(near37(c.lens, 50, 0.5));
    const ON_3dVector right_way = dn::vanishingViewDirection(c, ON_3dVector(-1, 0, 0));
    const ON_3dVector twin = dn::vanishingViewDirection(c, ON_3dVector(1, 0, 0));
    CHECK(right_way * f > 0.999);
    CHECK(near37(twin.x, -f.x, 1e-3) && near37(twin.y, -f.y, 1e-3) && near37(twin.z, f.z, 1e-3));
}

// A window command refusing the line's words: the line stops with that reason (not "there is no command").
TEST(batch37d_window_command_refuses_its_words)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player(run);
    player.setStartCommand([&](const std::string& name, const std::string& rest) {
        if (name != "ZoomExtents") return false;
        if (!rest.empty() && rest != "All") player.refuseLine("ZoomExtents does not know the option \"" + rest + "\"");
        return true;
    });
    player.play({{1, "ZoomExtents Everything"}}, "mcp");
    CHECK(player.stoppedAt() == 1);
    CHECK(has(player.stopReason(), "does not know the option \"Everything\""));
    player.play({{1, "ZoomExtents All"}}, "mcp");
    CHECK(player.stoppedAt() == -1);
}
