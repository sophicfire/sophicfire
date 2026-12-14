// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card OPT-CLICK (docs/commands/batch46_plan.md): clicking an option on the command line of a Name=Value command (Cloner,
// AddModifier, AddField ...) asks for its value in a short prompt of its own (a list, a number, a point) and gives the
// command Name=Value; Yes/No flips; Enter keeps the value, the Escape key goes back to the command's prompt; Name=Value
// and bare words typed work as before.
#include <string>

#include "core/Cloner.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Fields.h"
#include "core/Modifiers.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                       P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    // The index of the option named so in the current prompt (-1: none).
    int option(const std::string& name) const
    {
        const auto& o = run.prompt().options;
        for (size_t i = 0; i < o.size(); ++i)
            if (o[i].name == name) return int(i);
        return -1;
    }
    bool click(const std::string& name)
    {
        const int i = option(name);
        return i >= 0 && run.chooseOption(size_t(i));
    }
    std::string value(const std::string& name) const
    {
        const int i = option(name);
        return i >= 0 ? run.prompt().options[size_t(i)].value : std::string("<none>");
    }
};

}  // namespace

TEST(options_click_cloner)
{
    Session s;
    const dn::ObjectId src = s.doc.add(*box(P(-0.5, -0.5, -0.5), P(0.5, 0.5, 0.5)));
    s.doc.select(src);
    CHECK(s.run.start("Cloner"));
    CHECK(s.run.prompt().text.find("Values for the Grid cloner") == 0);
    CHECK(s.value("CountX") == "3");  // the mode's default shown
    CHECK(s.value("HideSources") == "Yes");

    // Mode clicked: a short prompt with the modes as its options; Radial clicked there sets it.
    CHECK(s.click("Mode"));
    CHECK(s.run.askingValue());
    CHECK(s.run.promptLine().find("Mode <Grid>") == 0);
    CHECK(s.option("Radial") >= 0 && s.option("Honeycomb") >= 0);
    CHECK(s.click("Radial"));
    CHECK(!s.run.askingValue());
    CHECK(s.value("Mode") == "Radial");
    CHECK(s.said.find("Unknown") == std::string::npos);

    // Typed: "Mode" alone asks the same way; a mode's start picks it; a bare mode word at the command's prompt as before.
    s.run.typed("Mode");
    CHECK(s.run.askingValue());
    s.run.typed("gri");
    CHECK(!s.run.askingValue() && s.value("Mode") == "Grid");
    s.run.typed("Linear");
    CHECK(s.value("Mode") == "Linear");
    s.run.typed("Mode=Grid");  // Name=Value as ever
    CHECK(s.value("Mode") == "Grid");

    // Origin clicked: a point clicked in a view (snapped by the window) gives Origin=x,y,z.
    CHECK(s.click("Origin"));
    CHECK(s.run.askingValue() && s.run.prompt().text.find("Click or type a point") != std::string::npos);
    CHECK(!s.run.prompt().selectObjects);
    s.run.input(dn::Input::picked(P(10, 20, 0)));
    CHECK(!s.run.askingValue());
    CHECK(s.value("Origin") == "10,20,0");

    // CountX clicked: a number typed; not a number is refused there and it still asks.
    CHECK(s.click("CountX"));
    CHECK(s.run.prompt().text.find("CountX <3>") == 0);
    s.run.typed("lots");
    CHECK(s.run.askingValue());
    CHECK(s.said.find("CountX takes a number") != std::string::npos);
    s.run.typed("5");
    CHECK(!s.run.askingValue() && s.value("CountX") == "5");

    // Enter with nothing keeps the value; the Escape key goes back to the command (which goes on).
    CHECK(s.click("CountY"));
    s.run.typed("");
    CHECK(!s.run.askingValue() && s.run.active() && s.value("CountY") == "3");
    CHECK(s.click("SpacingX"));
    s.run.escapeKey();
    CHECK(!s.run.askingValue() && s.run.active() && s.run.prompt().text.find("Values for the Grid cloner") == 0);
    s.run.typed("SpacingY=2");  // Name=Value at the command's prompt
    CHECK(s.value("SpacingY") == "2");
    // Name=Value typed while a value is asked: taken as ever.
    CHECK(s.click("SpacingX"));
    s.run.typed("SpacingX=4");
    CHECK(!s.run.askingValue() && s.value("SpacingX") == "4");

    // Yes/No flips at once.
    CHECK(s.click("HideSources"));
    CHECK(!s.run.askingValue() && s.value("HideSources") == "No");
    CHECK(s.click("HideSources"));
    CHECK(s.value("HideSources") == "Yes");
    s.run.typed("HideSources");  // typed alone: flips too
    CHECK(s.value("HideSources") == "No");

    // Variants: a list of its own.
    CHECK(s.click("Variants"));
    CHECK(s.option("Random") >= 0 && s.option("First") >= 0);
    s.run.escapeKey();

    // Made: 5 x 3 clones from 10,20,0, 4 apart in x.
    s.run.typed("");
    CHECK(!s.run.active());
    const dn::Object* cl = nullptr;
    for (const dn::Object& o : s.doc.objects())
        if (dn::isCloner(o)) cl = &o;
    CHECK(cl != nullptr);
    if (cl) {
        const auto d = dn::clonerOf(*cl->geometry);
        const auto clones = dn::clonesOf(s.doc, *cl);
        CHECK(d && d->mode == dn::ClonerMode::Grid);
        CHECK(clones && clones->size() == 15);
        CHECK(d && d->param("Origin") && d->param("Origin")->point.DistanceTo(P(10, 20, 0)) < 1e-9);
        CHECK(d && std::abs(d->number("SpacingX") - 4) < 1e-12 && std::abs(d->number("SpacingY") - 2) < 1e-12);
    }
    CHECK(s.said.find("Unknown") == std::string::npos);
}

TEST(options_click_escape_by_code_cancels)
{
    // Input::escape() given by code (a file opened, another command started) cancels the command, a value asked or not.
    Session s;
    s.doc.select(s.doc.add(*box(P(0, 0, 0), P(1, 1, 1))));
    s.run.start("Cloner");
    CHECK(s.click("CountX"));
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && !s.run.askingValue());
    // Another command started while a value is asked: the first is cancelled, its undo step dropped.
    s.run.start("Cloner");
    CHECK(s.click("Mode"));
    s.run.start("AddField", "");
    CHECK(s.run.active() && s.run.runningName() == "AddField" && !s.run.askingValue());
    s.run.input(dn::Input::escape());
}

TEST(options_click_cloner_held_options)
{
    // run_command's form (options with the name) is unchanged: Cloner Mode=Radial Count=6 Radius=4 makes it at once.
    Session s;
    s.doc.select(s.doc.add(*box(P(0, 0, 0), P(1, 1, 1))));
    s.run.holdOptions({{"Mode", "Radial"}, {"Count", "6"}, {"Radius", "4"}});
    s.run.start("Cloner");
    CHECK(!s.run.active());
    int clones = 0;
    for (const dn::Object& o : s.doc.objects())
        if (dn::isCloner(o))
            if (const auto c = dn::clonesOf(s.doc, o)) clones = int(c->size());
    CHECK(clones == 6);
}

TEST(options_click_add_modifier)
{
    Session s;
    const dn::ObjectId b = s.doc.add(*box(P(0, 0, 0), P(1, 1, 10)));
    s.doc.select(b);
    s.run.start("AddModifier");
    s.run.typed("Bend");
    CHECK(s.value("Type") == "Bend");
    // Type clicked: the types to choose from.
    CHECK(s.click("Type"));
    CHECK(s.run.askingValue() && s.option("Twist") >= 0 && s.option("Taper") >= 0);
    CHECK(s.click("Twist"));
    CHECK(!s.run.askingValue() && s.value("Type") == "Twist");
    // Degrees: a number typed.
    CHECK(s.click("Degrees"));
    CHECK(s.run.prompt().text.find("Type a number") != std::string::npos);
    s.run.typed("90");
    CHECK(s.value("Degrees") == "90");
    // Start, End: points (clicked or typed).
    CHECK(s.click("Start"));
    s.run.input(dn::Input::picked(P(0.5, 0.5, 0)));
    CHECK(s.value("Start") == "0.5,0.5,0");
    CHECK(s.click("End"));
    s.run.typed("0.5,0.5,10");
    CHECK(s.value("End") == "0.5,0.5,10");
    // Infinite, not set yet: asked Yes or No.
    CHECK(s.click("Infinite"));
    CHECK(s.run.askingValue() && s.option("Yes") >= 0 && s.option("No") >= 0);
    CHECK(s.click("No"));
    CHECK(s.value("Infinite") == "No");
    s.run.typed("");
    CHECK(!s.run.active());
    const dn::Object* o = s.doc.find(b);
    CHECK(o && o->modifiers && o->modifiers->layers.size() == 1);
    if (o && o->modifiers && !o->modifiers->layers.empty()) {
        const dn::Modifier& m = o->modifiers->layers.front();
        CHECK(m.kind == dn::ModKind::Twist);
        CHECK(std::abs(m.number("Degrees") - 90) < 1e-12);
    }
    CHECK(s.said.find("Unknown") == std::string::npos);
}

TEST(options_click_edit_modifiers)
{
    Session s;
    const dn::ObjectId b = s.doc.add(*box(P(0, 0, 0), P(1, 1, 10)));
    s.doc.select(b);
    s.run.start("AddModifier", "Type=Twist Degrees=45");
    CHECK(!s.run.active());
    s.doc.select(b);
    s.run.start("EditModifiers");
    // The only layer's values are offered with what they are now; On flips.
    CHECK(s.value("Degrees") == "45");
    CHECK(s.value("On") == "Yes");
    CHECK(s.click("Layer"));
    CHECK(s.run.askingValue() && s.option("m1") >= 0);
    CHECK(s.click("m1"));
    CHECK(s.value("Layer") == "m1");
    CHECK(s.click("Degrees"));
    s.run.typed("30");
    CHECK(s.value("Degrees") == "30");
    s.run.typed("");
    CHECK(!s.run.active());
    const dn::Object* o = s.doc.find(b);
    CHECK(o && o->modifiers && std::abs(o->modifiers->layers.front().number("Degrees") - 30) < 1e-12);
}

TEST(options_click_add_field)
{
    Session s;
    s.run.start("AddField");
    s.run.typed("Sphere");
    CHECK(s.value("Type") == "Sphere");
    CHECK(s.click("Radius"));
    s.run.typed("4");
    CHECK(s.value("Radius") == "4");
    CHECK(s.click("Blend"));
    CHECK(s.run.askingValue() && s.option("Multiply") >= 0);
    CHECK(s.click("Multiply"));
    CHECK(s.value("Blend") == "Multiply");
    CHECK(s.click("Center"));
    s.run.input(dn::Input::picked(P(1, 2, 3)));
    CHECK(s.value("Center") == "1,2,3");
    CHECK(s.click("Smooth"));  // Yes/No not set yet: asked
    CHECK(s.run.askingValue());
    s.run.typed("y");
    CHECK(s.value("Smooth") == "Yes");
    CHECK(s.click("Type"));
    CHECK(s.option("Box") >= 0 && s.option("Noise") >= 0);
    s.run.escapeKey();
    CHECK(s.value("Type") == "Sphere");
    s.run.typed("");
    CHECK(!s.run.active());
    const dn::Object* f = nullptr;
    for (const dn::Object& o : s.doc.objects())
        if (o.geometry && dn::isField(*o.geometry)) f = &o;
    CHECK(f != nullptr);
    if (f) {
        const auto def = dn::fieldOf(*f->geometry);
        CHECK(def && def->layers.size() == 1);
        if (def && !def->layers.empty()) {
            const dn::FieldLayer& l = def->layers.front();
            CHECK(l.kind == dn::FieldKind::Sphere && std::abs(l.radius - 4) < 1e-12 && l.blend == dn::FieldBlend::Multiply);
            CHECK(l.frame.origin.DistanceTo(P(1, 2, 3)) < 1e-9);
        }
    }
}

TEST(options_click_kinds)
{
    // valueOptions: the kind from what an option shows; Plain options (and every unmarked command's) are left alone.
    dn::Prompt p;
    p.valueOptions = true;
    CHECK(dn::CommandRunner::optionKind({"Cap", "Yes"}, p) == dn::OptionState::Kind::Toggle);
    CHECK(dn::CommandRunner::optionKind({"Count", "4"}, p) == dn::OptionState::Kind::Number);
    CHECK(dn::CommandRunner::optionKind({"Style", "Round"}, p) == dn::OptionState::Kind::Text);
    CHECK(dn::CommandRunner::optionKind({"Style", "Round", {"Round", "Flat"}}, p) == dn::OptionState::Kind::Choice);
    CHECK(dn::CommandRunner::optionKind({"Remove", ""}, p) == dn::OptionState::Kind::Plain);
    p.valueOptions = false;
    CHECK(dn::CommandRunner::optionKind({"Cap", "Yes"}, p) == dn::OptionState::Kind::Plain);
}

TEST(options_click_unmarked_fallback)
{
    // A command not marked: an option with a value whose name alone the command calls unknown is asked for its value
    // (its kind from the value shown) and given as Name=Value (Arch's Span; Bridge's "Unknown option.").
    Session s;
    s.run.start("Arch");
    CHECK(s.run.active() && s.value("Span") == "100");
    CHECK(s.click("Span"));
    CHECK(s.run.askingValue() && s.run.prompt().text.find("Span <100>. Type a number") == 0);
    s.run.typed("120");
    CHECK(!s.run.askingValue() && s.value("Span") == "120");
    CHECK(s.said.find("nknown") == std::string::npos);
    s.run.input(dn::Input::escape());
    s.said.clear();
    s.run.start("Bridge");
    CHECK(s.run.active() && s.option("Segments") >= 0);
    CHECK(s.click("Segments"));
    CHECK(s.run.askingValue());
    s.run.typed("4");
    CHECK(!s.run.askingValue() && s.value("Segments") == "4");
    CHECK(s.said.find("nknown") == std::string::npos);
    s.run.input(dn::Input::escape());
}
