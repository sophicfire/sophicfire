// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SDFR-2 (docs/commands/batch54_plan.md, "SDFR-2 完成"): SDFRegion's options driven the way a person does (an option
// clicked on the command line, then a value typed), the same for every SDF command's options; the live preview (worked
// out in the background, the objects it replaces hidden, Enter makes it); closed results for closed objects (no naked
// edges, the user's ball between two boxes).
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshHoles.h"
#include "core/Meshing.h"
#include "core/Modifiers.h"
#include "core/Sdf.h"
#include "core/SdfRegion.h"
#include "testing.h"

namespace {

std::unique_ptr<ON_Brep> boxR2(ON_3dPoint lo, ON_3dPoint hi)
{
    return std::unique_ptr<ON_Brep>(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(lo.x, lo.y, lo.z), ON_3dPoint(hi.x, lo.y, lo.z),
                                                                         ON_3dPoint(hi.x, hi.y, lo.z), ON_3dPoint(lo.x, hi.y, lo.z),
                                                                         ON_3dPoint(lo.x, lo.y, hi.z), ON_3dPoint(hi.x, lo.y, hi.z),
                                                                         ON_3dPoint(hi.x, hi.y, hi.z), ON_3dPoint(lo.x, hi.y, hi.z)}
                                                   .data()));
}

dn::SdfObject ballR2(double r, ON_3dPoint at)
{
    dn::SdfObject o;
    dn::SdfNode n;
    n.shape = dn::SdfShape::Sphere;
    n.size = ON_3dVector(r, r, r);
    n.name = "Ball";
    o.tree.root.children.push_back(n);
    o.toWorld = ON_Xform::TranslationTransformation(ON_3dVector(at));
    return o;
}

int nakedR2(const ON_Mesh& m)
{
    ON_Mesh c(m);
    c.CombineIdenticalVertices(true, true);
    const ON_MeshTopology& top = c.Topology();
    int n = 0;
    for (int e = 0; e < top.m_tope.Count(); ++e) n += top.m_tope[e].m_topf_count == 1;
    return n;
}

struct SessionR2 {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    SessionR2()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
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
    // The preview worked out (the window polls a few times a second; here until it is there, at most 60 s).
    dn::Preview previewDone()
    {
        dn::Preview pv = run.preview(ON_3dPoint::UnsetPoint);
        const auto t0 = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(60)) {
            run.poll();
            pv = run.preview(ON_3dPoint::UnsetPoint);
            if (!pv.readout.empty()) {
                // A newer one may still be running (an option changed): wait until polling brings nothing new.
                bool more = false;
                for (int i = 0; i < 400 && !more; ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    more = run.poll();
                }
                if (!more) return run.preview(ON_3dPoint::UnsetPoint);
                continue;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return pv;
    }
};

// A box and a ball (an SDF object) on its top.
void boxAndBall(SessionR2& s, dn::ObjectId& box, dn::ObjectId& sdf)
{
    box = s.doc.add(*boxR2(ON_3dPoint(0, 0, 0), ON_3dPoint(40, 40, 10)));
    const dn::SdfObject b = ballR2(6, ON_3dPoint(20, 20, 10));
    sdf = s.doc.add(dn::sdfObjectMesh(b.tree, b.toWorld));
}

}  // namespace

// What the user did (12-08): Blend clicked on the command line, then 10 typed. It said 'Unknown input: "10"'.
TEST(sdfr2_options_click_then_value)
{
    SessionR2 s;
    dn::ObjectId box = 0, sdf = 0;
    boxAndBall(s, box, sdf);
    // At the first prompt (nothing selected yet), as in the user's picture.
    CHECK(s.run.start("SDFRegion"));
    CHECK(s.run.prompt().text.find("Select surfaces") == 0);
    CHECK(s.click("Blend"));
    CHECK(s.run.askingValue());
    CHECK(s.run.promptLine().find("Blend <0>") == 0);
    s.run.typed("10");
    CHECK(!s.run.askingValue() && s.value("Blend") == "10");
    CHECK(s.said.find("Unknown") == std::string::npos);
    // Op and Mode from their lists: clicked, then the choice clicked or its start typed.
    CHECK(s.click("Op"));
    CHECK(s.run.askingValue() && s.option("Subtract") >= 0 && s.option("Intersect") >= 0);
    CHECK(s.click("Subtract"));
    CHECK(s.value("Op") == "Subtract");
    CHECK(s.click("Mode"));
    s.run.typed("rep");
    CHECK(s.value("Mode") == "Replace");
    // MaxDepth and Resolution: numbers; a word is refused there and it still asks.
    CHECK(s.click("MaxDepth"));
    s.run.typed("deep");
    CHECK(s.run.askingValue() && s.said.find("MaxDepth takes a number") != std::string::npos);
    s.run.typed("6");
    CHECK(s.value("MaxDepth") == "6");
    CHECK(s.click("Resolution"));
    s.run.typed("48");
    CHECK(s.value("Resolution") == "48");
    // Typed as Name=Value, a bare choice word, an option's name alone (asks, as clicking does).
    s.run.typed("Blend=2.5");
    CHECK(s.value("Blend") == "2.5");
    s.run.typed("Intersect");
    CHECK(s.value("Op") == "Intersect");
    s.run.typed("auto");
    CHECK(s.value("Mode") == "Auto");
    s.run.typed("Blend");
    CHECK(s.run.askingValue());
    s.run.typed("3");
    CHECK(s.value("Blend") == "3");
    // Bad values are said, the old ones kept.
    s.run.typed("Op=Sideways");
    CHECK(s.value("Op") == "Intersect" && s.said.find("Op takes Union, Subtract or Intersect") != std::string::npos);
    // A number alone (no option clicked first) is not guessed: the answer says how options are given.
    s.run.typed("10");
    CHECK(s.said.find("Blend=10") != std::string::npos && s.value("Blend") == "3");
    // The options carry on to the second prompt and into the layer.
    s.run.typed("Op=Union");
    s.doc.setSelection({box});
    s.run.input(dn::Input::enter());
    CHECK(s.run.active() && s.run.prompt().text.find("SDF object") != std::string::npos);
    CHECK(s.value("Blend") == "3" && s.value("Resolution") == "48");
    CHECK(s.click("Blend"));
    s.run.typed("1.5");
    CHECK(s.value("Blend") == "1.5");
    s.doc.setSelection({sdf});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const dn::Object* o = s.doc.find(box);
    CHECK(o && o->modifiers && !o->modifiers->layers.empty());
    if (o && o->modifiers && !o->modifiers->layers.empty()) {
        const dn::Modifier& m = o->modifiers->layers.back();
        CHECK(std::abs(m.number("Blend") - 1.5) < 1e-12 && std::abs(m.number("MaxDepth") - 6) < 1e-12 && m.param("Op")->text == "Union");
        CHECK(std::abs(m.number("Resolution") - 48) < 1e-12);
    }
}

// Every SDF command's options with a value, clicked on the command line: each is asked for (or flipped) and the value
// typed goes to it; none answers 'Unknown'.
TEST(sdfr2_every_sdf_command_option_click)
{
    struct Case {
        const char* command;
        bool selectSdf;  // the SDF object selected first
        bool selectBox;  // the box selected first
    };
    const Case cases[] = {{"SDFNew", false, false},  {"SDFAdd", true, false},    {"SDFEdit", true, false}, {"SDFPushPull", true, false},
                          {"SDFFromObjects", false, true}, {"SDFToMesh", true, false}, {"SDFToNURBS", true, false}, {"SDFRegion", true, true}};
    for (const Case& c : cases) {
        SessionR2 s;
        dn::ObjectId box = 0, sdf = 0;
        boxAndBall(s, box, sdf);
        std::vector<dn::ObjectId> sel;
        if (c.selectSdf) sel.push_back(sdf);
        if (c.selectBox) sel.push_back(box);
        s.doc.setSelection(sel);
        CHECK(s.run.start(c.command));
        if (!s.run.active()) {
            std::printf("    %s ended at once\n", c.command);
            continue;
        }
        const std::vector<dn::OptionState> opts = s.run.prompt().options;
        int asked = 0, flipped = 0;
        std::string bad;
        for (const dn::OptionState& o : opts) {
            if (o.value.empty()) continue;  // an action
            if (!s.run.active()) break;
            const size_t saidBefore = s.said.size();
            const std::string before = s.value(o.name);
            if (!s.click(o.name)) continue;
            if (s.run.askingValue()) {
                ++asked;
                // A different value: the second choice, or a number.
                std::string v = "48";  // within every number option's range (Cells, Resolution and Quads start at 8 or more)
                if (s.run.prompt().options.size() >= 2) v = s.run.prompt().options[1].name == before ? s.run.prompt().options[0].name : s.run.prompt().options[1].name;
                else if (s.run.prompt().text.find("point") != std::string::npos) v = "1,2,3";
                s.run.typed(v);
            } else {
                ++flipped;
            }
            const std::string after = s.said.substr(saidBefore);
            if (after.find("Unknown") != std::string::npos || after.find("unknown") != std::string::npos)
                bad += std::string(" ") + o.name + " (" + after.substr(0, after.find('\n')) + ")";
            if (s.run.askingValue()) {
                bad += std::string(" ") + o.name + " (still asking)";
                s.run.escapeKey();
            }
        }
        std::printf("    %s: %d option(s) asked, %d flipped%s%s\n", c.command, asked, flipped, bad.empty() ? "" : "; refused:", bad.c_str());
        CHECK(bad.empty());
        if (s.run.active()) s.run.input(dn::Input::escape());
    }
}

// The preview: once the objects and the SDF object are known it is worked out in the background (coarse), the objects it
// replaces hidden; an option changed works it out again; Enter makes it and shows them again; Escape leaves them as they
// were.
TEST(sdfr2_live_preview)
{
    SessionR2 s;
    dn::ObjectId box = 0, sdf = 0;
    boxAndBall(s, box, sdf);
    s.doc.setSelection({box, sdf});
    CHECK(s.run.start("SDFRegion", "Blend=2"));
    const auto t0 = std::chrono::steady_clock::now();
    dn::Preview pv = s.previewDone();
    const double first = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    first preview %.3f s: %s\n", first, pv.readout.c_str());
    CHECK(pv.meshes.size() == 1 && pv.readout.find("Preview") == 0);
    CHECK(s.doc.stepHidden(box) && s.doc.stepHidden(sdf));
    CHECK(!s.doc.find(box)->modifiers);  // nothing made yet
    // The ball's top is in the preview (union): z up to about 16.
    double top = -1e300;
    if (!pv.meshes.empty() && pv.meshes[0].mesh)
        for (const auto& v : pv.meshes[0].mesh->vertices) top = std::max(top, v.z);
    std::printf("    preview top %.2f (16)\n", top);
    CHECK(std::abs(top - 16) < 0.8);
    // Subtract: worked out again; the top is the box's again.
    const auto t1 = std::chrono::steady_clock::now();
    s.run.typed("Op=Subtract");
    pv = s.previewDone();
    std::printf("    after Op=Subtract %.3f s: %s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count(), pv.readout.c_str());
    top = -1e300;
    if (!pv.meshes.empty() && pv.meshes[0].mesh)
        for (const auto& v : pv.meshes[0].mesh->vertices) top = std::max(top, v.z);
    CHECK(std::abs(top - 10) < 0.05);
    // Several changes at once (a slider moving): only the last is shown.
    for (const char* b : {"~Blend=1", "~Blend=1.5", "~Blend=2.5", "Blend=3"}) s.run.typed(b);
    pv = s.previewDone();
    CHECK(s.value("Blend") == "3" && pv.meshes.size() == 1);
    // Enter: made; shown again.
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(!s.doc.stepHidden(box) && !s.doc.stepHidden(sdf));
    CHECK(s.doc.find(box)->modifiers && s.doc.find(box)->modifiers->layers.back().param("Op")->text == "Subtract");

    // Escape: nothing made, nothing hidden.
    SessionR2 e;
    boxAndBall(e, box, sdf);
    e.doc.setSelection({box});
    CHECK(e.run.start("SDFRegion"));
    CHECK(e.run.prompt().text.find("Select the SDF object") == 0);
    CHECK(e.run.preview(ON_3dPoint::UnsetPoint).meshes.empty());  // no SDF object yet
    e.doc.setSelection({sdf});  // picked at the second prompt: the preview starts
    pv = e.previewDone();
    CHECK(pv.meshes.size() == 1 && e.doc.stepHidden(box));
    e.run.input(dn::Input::escape());
    CHECK(!e.run.active() && !e.doc.stepHidden(box) && !e.doc.stepHidden(sdf) && !e.doc.find(box)->modifiers);
}

// The user's scene (12-08): a ball between two boxes, worked into both (Replace: the ball changes the topology). Every
// result closed; the same with a blend; a box made of two joined boxes too.
TEST(sdfr2_replace_closed)
{
    struct Scene {
        const char* name;
        double blend;
        int resolution;
    };
    for (const Scene& sc : {Scene{"sharp", 0, 64}, Scene{"blend 3", 3, 64}, Scene{"blend 3, res 96", 3, 96}, Scene{"blend 1, res 40", 1, 40}}) {
        auto low = boxR2(ON_3dPoint(0, 0, 0), ON_3dPoint(30, 30, 20));
        auto tall = boxR2(ON_3dPoint(38, 20, 0), ON_3dPoint(70, 52, 45));
        const dn::SdfObject ball = ballR2(11, ON_3dPoint(34, 25, 16));
        for (const ON_Brep* b : {low.get(), tall.get()}) {
            dn::SdfRegionSettings st;
            st.blend = sc.blend;
            st.resolution = sc.resolution;
            st.mode = "Auto";
            const auto r = dn::sdfRegionApply(*b, ball, nullptr, st);
            const auto* m = r.geometry ? ON_Mesh::Cast(r.geometry.get()) : nullptr;
            const int nk = m ? nakedR2(*m) : -1;
            std::printf("    %s, %s box: %s; naked %d\n", sc.name, b == low.get() ? "low" : "tall", r.geometry ? r.text().c_str() : r.why.c_str(), nk);
            CHECK(m && nk == 0);
            if (m && nk && std::getenv("DN_SDFR2_HOLES")) {
                ON_Mesh c(*m);
                c.CombineIdenticalVertices(true, true);
                for (const auto& h : dn::meshHoles(c)) {
                    std::printf("      hole %zu corners, length %.4g area %.3g:", h.points.size(), h.length, h.area);
                    for (const auto& p : h.points) std::printf(" (%.5f %.5f %.5f)", p.x, p.y, p.z);
                    std::printf("\n");
                }
            }
        }
    }
}

// What the user saw (12-08): a part made by SDFFromObjects had its gumball at the model's origin, not on the part.
TEST(sdfr2_field_part_gumball_at_its_middle)
{
    SessionR2 s;
    const dn::ObjectId box = s.doc.add(*boxR2(ON_3dPoint(100, 50, 20), ON_3dPoint(140, 90, 60)));
    s.doc.setSelection({box});
    s.run.start("SDFFromObjects", "Cells=24");
    s.run.input(dn::Input::enter());
    dn::ObjectId sdf = 0;
    for (const auto& o : s.doc.objects())
        if (o.geometry && dn::isSdf(*o.geometry)) sdf = o.id;
    CHECK(sdf != 0);
    if (!sdf) return;
    s.doc.setSelection({sdf});
    s.run.start("SDFEdit", "");
    s.run.input(dn::Input::typed("Part=0"));
    const auto& st = dn::sdfEditState();
    CHECK(st.active && st.frame.has_value());
    if (st.frame) CHECK(st.frame->origin.DistanceTo(ON_3dPoint(120, 70, 40)) < 1e-6);
    // Scale about that middle keeps the middle where it is.
    s.run.input(dn::Input::typed("Scale=2"));
    const auto& st2 = dn::sdfEditState();
    if (st2.frame) CHECK(st2.frame->origin.DistanceTo(ON_3dPoint(120, 70, 40)) < 1e-3);
    s.run.input(dn::Input::enter());
}
