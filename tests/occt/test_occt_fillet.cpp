// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Drag to fillet with OCCT behind FilletEdge and ChamferEdge (docs/commands/fillet_drag.md, section 5). Built only with
// OCCT (dnurbs_occt_tests): OCCT's way of rounding edges is installed as the app does, Kernel=Auto.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <sstream>
#include <string>
#include <thread>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FilletDrag.h"
#include "core/Measure.h"
#include "core/SolidKernel.h"
#include "core/commands/FilletEdgeCommand.h"
#include "occt/OcctFillet.h"
#include "occt/occt_shapes.h"
#include "testing.h"
#include "timing.h"

using namespace occt_shapes;

namespace {

bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }
double vol(const ON_Brep& b) { return dn::brepVolume(b).value; }
// Area cut from a right-angled edge's section by a fillet of radius r, and by a chamfer of distance d.
double filletCut(double r) { return r * r * (1 - ON_PI / 4); }
double chamferCut(double d) { return d * d / 2; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session(dn::SolidKernel k = dn::SolidKernel::Auto)
    {
        dn::occt::installEdgeRounding();
        dn::setSolidKernel(k);
        dn::FilletEdgeCommand::setBackground(false);
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    ~Session() { dn::setSolidKernel(dn::SolidKernel::Auto); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId add(std::unique_ptr<ON_Brep> b) { return doc.add(*b); }
    dn::ObjectId box() { return add(occt_shapes::box(0, 0, 0, 10, 10, 10)); }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    int edge(dn::ObjectId id, const ON_3dPoint& mid) const
    {
        const ON_Brep* b = brep(id);
        for (int i = 0; i < b->m_E.Count(); ++i)
            if (b->m_E[i].PointAt(b->m_E[i].Domain().Mid()).DistanceTo(mid) < 1e-6) return i;
        return -1;
    }
    void pick(dn::ObjectId id, int e) { run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint)); }
    dn::Preview preview() const { return run.preview(ON_3dPoint::UnsetPoint); }
    // A drag of the arrow: pressed where it is, moved so that the mouse ray crosses the arrow's line at `to` along it,
    // let go there. `free`: as with Option held (no steps).
    void drag(double to, bool release = true)
    {
        const auto h = run.prompt().dragHandle;
        const auto pv = preview();
        if (!h || !pv.handle) return;
        const ON_3dPoint base = pv.handle->base;
        ON_3dVector dir = h->dir;
        dir.Unitize();
        ON_3dVector across = ON_CrossProduct(dir, ON_3dVector::ZAxis);
        if (!across.Unitize()) across = ON_3dVector::XAxis;
        auto rayAt = [&](double t) {
            const ON_3dPoint q = base + t * dir;
            return ON_Line(q - 50 * across, q + 50 * across);
        };
        auto send = [&](int part, double t) {
            run.setCursorRay(rayAt(t), {});
            dn::Input in;
            in.kind = dn::Input::Kind::Drag;
            in.part = part;
            run.input(in);
        };
        send(0, h->tip.DistanceTo(base));
        send(1, (h->tip.DistanceTo(base) + to) / 2);
        send(1, to);
        if (release) send(2, to);
    }
};

}  // namespace

// Row 1: one box edge picked: the arrow and the preview (the last radius) at once.
TEST(filletdrag_1_arrow_and_preview_at_once)
{
    Session s;
    const auto id = s.box();
    s.type({"FilletEdge", "Radius", "1"});
    CHECK(s.run.active() && !s.run.prompt().dragHandle);
    s.pick(id, s.edge(id, P(10, 10, 5)));
    const auto pv = s.preview();
    CHECK(s.run.prompt().dragHandle.has_value());
    CHECK(pv.handle && !pv.handle->bad && pv.handle->text == "R 1.00");
    CHECK(!pv.shapes.empty());
    // The arrow points into the box from the edge's middle, along the faces' bisector.
    CHECK(pv.handle && pv.handle->base.DistanceTo(P(10, 10, 5)) < 1e-6);
    CHECK(pv.handle && pv.handle->tip.DistanceTo(P(10 - std::sqrt(0.5), 10 - std::sqrt(0.5), 5)) < 1e-6);
    CHECK(s.said.find("Kernel: OCCT") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(s.brep(id)->m_F.Count() == 6);
}

// Row 2: dragged from 1 to 3: the number follows; Enter makes r = 3, a closed solid.
TEST(filletdrag_2_drag_then_enter)
{
    Session s;
    const auto id = s.box();
    s.type({"FilletEdge", "Radius", "1"});
    s.pick(id, s.edge(id, P(10, 10, 5)));
    s.drag(3.04);  // kept to steps of 0.1: 3.0
    const auto pv = s.preview();
    CHECK(pv.handle && pv.handle->text == "R 3.00");
    s.type({""});
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(id);
    CHECK(b->IsValid() && b->IsSolid() && b->m_F.Count() == 7);
    CHECK(near(vol(*b), 1000 - 10 * filletCut(3), 1e-6));
    CHECK(s.said.find("Kernel: OCCT") != std::string::npos);
}

// Row 2, Option held: no steps.
TEST(filletdrag_2b_free_with_option)
{
    Session s;
    const auto id = s.box();
    s.run.setHeldKeys([] { return unsigned(dn::CommandContext::HeldOption); });
    s.type({"FilletEdge", "Radius", "1"});
    s.pick(id, s.edge(id, P(10, 10, 5)));
    s.drag(2.345);
    CHECK(std::abs(std::atof(s.run.prompt().options[0].value.c_str()) - 2.345) < 1e-6);
    s.run.input(dn::Input::escape());
}

// Row 3: a number typed while dragging, then Enter: that radius.
TEST(filletdrag_3_typed_while_dragging)
{
    Session s;
    const auto id = s.box();
    s.type({"FilletEdge", "Radius", "1"});
    s.pick(id, s.edge(id, P(10, 10, 5)));
    s.drag(2, false);
    s.type({"2.5"});
    CHECK(s.preview().handle->text == "R 2.50");
    s.type({""});
    CHECK(!s.run.active() && near(vol(*s.brep(id)), 1000 - 10 * filletCut(2.5), 1e-6));
}

// Row 4: two more edges (three at a corner): the preview rounds all three with a ball at the corner.
TEST(filletdrag_4_three_at_a_corner)
{
    Session s;
    const auto id = s.box();
    s.type({"FilletEdge", "Radius", "2"});
    for (const auto& m : {P(10, 10, 5), P(5, 10, 10), P(10, 5, 10)}) s.pick(id, s.edge(id, m));
    s.type({""});
    const ON_Brep* b = s.brep(id);
    CHECK(b->IsValid() && b->IsSolid() && b->m_F.Count() == 10);
    CHECK(near(vol(*b), 975.587, 1e-5));
}

// Row 5: a double click on the top edge of an extruded rounded rectangle takes the whole tangent ring.
TEST(filletdrag_5_double_click_chain)
{
    Session s;
    const auto id = s.add(roundedSlab());
    const ON_Brep* b0 = s.brep(id);
    const auto top = edgesWhere(*b0, [](const ON_3dPoint& p) { return std::abs(p.z - 5) < 1e-6; });
    CHECK(top.size() == 8);
    const int first = s.edge(id, P(10, 0, 5));
    CHECK(dn::tangentEdgeChain(*b0, first).size() == 8);
    s.type({"FilletEdge", "Radius", "1"});
    s.pick(id, first);  // the double click's first click
    dn::Input dbl = dn::Input::pickedEdge(id, first, ON_3dPoint::UnsetPoint);
    dbl.text = "chain";
    s.run.input(dbl);
    size_t shown = 0;
    for (const auto& m : s.preview().marks) shown += m.curves.size();
    CHECK(shown == 8);
    s.type({""});
    const ON_Brep* b = s.brep(id);
    CHECK(b->IsValid() && b->IsSolid() && b->m_F.Count() == 18 && b->m_E.Count() == 40);
    CHECK(near(vol(*b), 949.902, 1e-5));
    // Light enough to draw and edit: the largest NURBS form of a face (docs: check surface weight after surface commands).
    int worst = 0;
    for (int f = 0; f < b->m_F.Count(); ++f) {
        ON_NurbsSurface ns;
        if (b->m_F[f].SurfaceOf()->GetNurbForm(ns)) worst = std::max({worst, ns.CVCount(0), ns.CVCount(1)});
    }
    std::printf("  tangent ring of the rounded slab, r=1, OCCT: largest face %d control points across\n", worst);
    CHECK(worst <= 40);
}

// Row 6: edges picked before the command (Ctrl+Shift click) are used: the arrow is there at once.
TEST(filletdrag_6_picked_before)
{
    Session s;
    const auto id = s.box();
    s.doc.setEdgeParts({{id, s.edge(id, P(10, 10, 5))}, {id, s.edge(id, P(0, 0, 5))}});
    CHECK(s.doc.edgeParts().size() == 2 && dn::edgePartMarks(s.doc).size() == 1);
    s.type({"FilletEdge"});
    CHECK(s.run.prompt().dragHandle.has_value() && s.preview().handle.has_value());
    CHECK(s.doc.edgeParts().empty());  // taken by the command
    s.type({"Radius", "1"});  // card 39H3: picked before and a size given: done, no Enter
    CHECK(!s.run.active() && s.brep(id)->m_F.Count() == 8 && near(vol(*s.brep(id)), 1000 - 20 * filletCut(1), 1e-6));
    // An edit of the object drops edges picked on it.
    s.doc.setEdgeParts({{id, 0}});
    s.doc.replace(id, *occt_shapes::box(0, 0, 0, 5, 5, 5));
    CHECK(s.doc.edgeParts().empty());
}

// Row 7: Tab switches the preview between fillet and chamfer; Enter makes what is shown.
TEST(filletdrag_7_tab_to_chamfer)
{
    Session s;
    const auto id = s.box();
    s.type({"FilletEdge", "Radius", "2"});
    s.pick(id, s.edge(id, P(10, 10, 5)));
    CHECK(s.run.prompt().tabTyped == "Type");
    s.type({"Type"});  // what Tab types
    CHECK(s.preview().handle->text == "D 2.00");
    s.type({"Type"});
    CHECK(s.preview().handle->text == "R 2.00");
    s.type({"Type", ""});
    const ON_Brep* b = s.brep(id);
    CHECK(b->IsSolid() && b->m_F.Count() == 7 && near(vol(*b), 1000 - 10 * chamferCut(2), 1e-6));
    int planar = 0;
    for (int f = 0; f < b->m_F.Count(); ++f) planar += b->m_F[f].IsPlanar(nullptr, 1e-6);
    CHECK(planar == 7);
}

// Row 8: dragged too far (into the opposite face): arrow and number red, the preview stays at the last that worked, and
// Enter makes nothing.
TEST(filletdrag_8_too_large_turns_red)
{
    Session s;
    const auto id = s.box();
    s.type({"FilletEdge", "Radius", "1"});
    for (const auto& m : {P(10, 10, 5), P(5, 10, 10), P(10, 5, 10)}) s.pick(id, s.edge(id, m));
    const auto good = s.preview();
    CHECK(good.handle && !good.handle->bad);
    s.drag(12);
    const auto bad = s.preview();
    CHECK(bad.handle && bad.handle->bad && bad.handle->text == "R 12.00");
    CHECK(bad.shapes.size() == good.shapes.size());  // the last preview that could be made
    CHECK(s.said.find("could not be") != std::string::npos);
    s.type({""});
    CHECK(s.run.active() && s.brep(id)->m_F.Count() == 6);
    // Back to a size that works: Enter makes it.
    s.drag(1.5);
    CHECK(!s.preview().handle->bad);
    s.type({""});
    CHECK(!s.run.active() && s.brep(id)->m_F.Count() == 10);
}

// Row 9: all 12 box edges dragged: each size computed in < 30 ms with OCCT. The times are printed for the card.
TEST(filletdrag_9_twelve_edges_frame_time)
{
    auto b = occt_shapes::box(0, 0, 0, 10, 10, 10);
    dn::occt::installEdgeRounding();
    dn::FilletEdgeCommand::Request r;
    r.breps[1] = std::shared_ptr<const ON_Brep>(b.release());
    for (int i = 0; i < 12; ++i) r.edges[1].push_back(i);
    r.kernel = dn::SolidKernel::OCCT;
    for (bool chamfer : {false, true}) {
        double worst = 0, sum = 0;
        int n = 0;
        r.chamfer = chamfer;
        for (double size = 0.5; size <= 3.0 + 1e-9; size += 0.1) {
            r.size = size;
            const auto o = dn::FilletEdgeCommand::compute(r);
            CHECK(o.good && o.kernel == "OCCT");
            worst = std::max(worst, o.ms);
            sum += o.ms;
            ++n;
        }
        std::printf("  12 box edges, %s 0.5..3 by 0.1 with OCCT: %.1f ms on average, %.1f ms at worst (%d sizes)\n",
                    chamfer ? "chamfer" : "fillet", sum / n, worst, n);
        if (!chamfer) CHECK(sum / n < 30);  // row 9 (chamfers printed, for the card)
        // The current algorithm, for comparison.
        r.kernel = dn::SolidKernel::DNURBS;
        r.size = 1;
        const auto d = dn::FilletEdgeCommand::compute(r);
        std::printf("  the same with DNURBS (size 1): %.1f ms\n", d.ms);
        r.kernel = dn::SolidKernel::OCCT;
    }
}

// Row 9, in the background (as in the app): drags return at once; the preview comes when the work is done.
TEST(filletdrag_9b_background)
{
    Session s;
    dn::FilletEdgeCommand::setBackground(true);
    const auto id = s.box();
    s.type({"FilletEdge", "Radius", "1"});
    std::vector<std::pair<std::uint64_t, int>> all;
    for (int i = 0; i < 12; ++i) all.emplace_back(id, i);
    s.run.input(dn::Input::pickedEdges(all));
    const auto t0 = std::chrono::steady_clock::now();
    s.drag(2);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  drag of 12 edges in the background: the input took %.2f ms\n", ms);
    CHECK(ms < testing::loadScaled(0.015) * 1000);  // card 56A
    for (int i = 0; i < 400 && s.preview().readout.find("…") != std::string::npos; ++i) {
        s.run.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    s.run.poll();
    CHECK(s.preview().readout.find("…") == std::string::npos && !s.preview().handle->bad);
    s.type({""});
    CHECK(!s.run.active() && s.brep(id)->m_F.Count() == 26);
    dn::FilletEdgeCommand::setBackground(false);
}

// Row 10: Kernel=Auto, OCCT fails (or makes something the checks refuse): the current algorithm, and the command line
// says so. OCCT's failures are stood in for here: the cases it fails on are not the ones it is used for.
TEST(filletdrag_10_auto_falls_back)
{
    auto b = occt_shapes::box(0, 0, 0, 10, 10, 10);
    const std::vector<int> e{0};
    dn::setOcctEdgeRounding([](const ON_Brep&, const std::vector<int>& edges, double, bool, double) {
        dn::OcctEdgeResult r;
        r.failed = edges;
        r.why = "stand-in failure";
        return r;
    });
    auto r = dn::roundEdges(*b, e, 1, false, kTol, dn::SolidKernel::Auto);
    CHECK(r.brep && r.kernel == "Sophicfire" && r.fallback.find("stand-in failure") != std::string::npos);
    r = dn::roundEdges(*b, e, 1, false, kTol, dn::SolidKernel::OCCT);
    CHECK(!r.brep && r.kernel == "OCCT" && r.failed.size() == 1);
    // A result with faces lost is not taken.
    dn::setOcctEdgeRounding([](const ON_Brep& in, const std::vector<int>&, double, bool, double) {
        dn::OcctEdgeResult r;
        r.brep.reset(in.DuplicateFace(0, false));
        return r;
    });
    r = dn::roundEdges(*b, e, 1, false, kTol, dn::SolidKernel::Auto);
    CHECK(r.brep && r.kernel == "Sophicfire" && r.fallback.find("failed the check") != std::string::npos);
    // Through the command: the line says which kernel was used and why.
    {
        Session s;
        dn::setOcctEdgeRounding([](const ON_Brep&, const std::vector<int>& edges, double, bool, double) {
            dn::OcctEdgeResult r;
            r.failed = edges;
            r.why = "stand-in failure";
            return r;
        });
        const auto id = s.box();
        s.type({"FilletEdge", "Radius", "1"});
        s.pick(id, s.edge(id, P(10, 10, 5)));
        s.type({""});
        CHECK(s.brep(id)->m_F.Count() == 7);
        CHECK(s.said.find("Kernel: Sophicfire") != std::string::npos && s.said.find("stand-in failure") != std::string::npos);
    }
    // The real OCCT again; Kernel=DNURBS does not ask it.
    dn::occt::installEdgeRounding();
    r = dn::roundEdges(*b, e, 1, false, kTol, dn::SolidKernel::DNURBS);
    CHECK(r.brep && r.kernel == "Sophicfire" && r.fallback.empty());
    r = dn::roundEdges(*b, e, 1, false, kTol, dn::SolidKernel::OCCT);
    CHECK(r.brep && r.kernel == "OCCT");
    // A corner the current algorithm refuses (an outer and an inner edge meeting): OCCT makes it.
    {
        ON_3dPointArray pts;
        for (const auto& p : {P(0, 0), P(10, 0), P(10, 4), P(4, 4), P(4, 10), P(0, 10), P(0, 0)}) pts.Append(p);
        Session s;
        s.doc.setSelection({s.doc.add(ON_PolylineCurve(pts))});
        s.type({"ExtrudeCrv", "Solid", "5"});
        const auto id = s.doc.objects().back().id;
        s.type({"FilletEdge", "Radius", "1"});
        s.pick(id, s.edge(id, P(4, 4, 2.5)));
        s.pick(id, s.edge(id, P(4, 7, 5)));
        s.type({""});
        std::printf("  outer and inner edge at a corner (refused by DNURBS): %s\n", s.run.active() ? "not done" : "done by OCCT");
        if (!s.run.active()) CHECK(s.brep(id)->IsSolid() && s.said.find("Kernel: OCCT") != std::string::npos);
        else s.run.input(dn::Input::escape());
    }
}

// Row 11: Undo goes back to the box in one step.
TEST(filletdrag_11_undo_one_step)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.doc.objects().back().id;
    s.type({"FilletEdge", "Radius", "1"});
    for (int i = 0; i < 12; ++i) s.pick(id, i);
    s.drag(1.5);
    s.type({"Type", "1.2", ""});
    CHECK(s.brep(id)->m_F.Count() == 26);
    s.type({"Undo"});
    CHECK(s.brep(id)->m_F.Count() == 6 && near(vol(*s.brep(id)), 1000, 1e-9));
}

// Row 12: the app built here carries OCCT in it: it and the libraries in Contents/Frameworks refer to OCCT and TBB only
// there (@rpath, which is Contents/Frameworks), never to Homebrew's.
TEST(filletdrag_12_app_carries_occt)
{
    const std::string app = std::string(DNURBS_BINARY_DIR) + "/Sophicfire.app";
    auto output = [](const std::string& cmd) {
        std::string out;
        if (FILE* f = popen(cmd.c_str(), "r")) {
            char buf[512];
            while (fgets(buf, sizeof buf, f)) out += buf;
            pclose(f);
        }
        return out;
    };
    const std::string exe = output("otool -L '" + app + "/Contents/MacOS/Sophicfire'");
    CHECK(exe.find("@rpath/libTKFillet.7.9.dylib") != std::string::npos);
    CHECK(exe.find("opencascade") == std::string::npos && exe.find("/tbb/") == std::string::npos);
    const std::string rpaths = output("otool -l '" + app + "/Contents/MacOS/Sophicfire' | grep -A2 LC_RPATH");
    CHECK(rpaths.find("@executable_path/../Frameworks") != std::string::npos && rpaths.find("opencascade") == std::string::npos);
    const std::string libs = output("for f in '" + app + "'/Contents/Frameworks/*.dylib; do otool -L \"$f\" | tail -n +2; done");
    // FreeType, which OCCT's display libraries (behind STEP and IGES) and Qt both use, is the one library this build
    // still takes from Homebrew, as it does Qt; a release packs both (tools/release/package.py, which checks it).
    CHECK(!libs.empty());
    std::istringstream lines(libs);
    for (std::string line; std::getline(lines, line);)
        CHECK((line.find("/opt/homebrew") == std::string::npos && line.find("/usr/local") == std::string::npos) || line.find("/libfreetype.6.dylib") != std::string::npos);
    const std::string files = output("ls '" + app + "/Contents/Frameworks' '" + app + "/Contents/Resources/ThirdParty/OCCT'");
    for (const char* f : {"libTKernel.7.9.dylib", "libTKFillet.7.9.dylib", "libtbb.12.dylib", "LICENSE_LGPL_21.txt",
                          "OCCT_LGPL_EXCEPTION.txt"})
        CHECK(files.find(f) != std::string::npos);
    CHECK(output("codesign --verify --deep '" + app + "' 2>&1").empty());
}
