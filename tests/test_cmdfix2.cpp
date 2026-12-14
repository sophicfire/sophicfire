// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CMDFIX2: ten command problems met while an AI modeled a car with commands. One test
// per problem that the core can show (9 is MCP's; 15 is also run live: tests/mcp/test_cmdfix2_live.py).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/ObjectDisplayMode.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/SubDShape.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    // Plays the lines; true when they all ran to their end and nothing waits.
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    bool saidPart(const std::string& part) const
    {
        return std::any_of(said.begin(), said.end(), [&](const std::string& s) { return s.find(part) != std::string::npos; });
    }
    dn::ObjectId newest() const
    {
        dn::ObjectId id = 0;
        for (const dn::Object& o : doc.objects()) id = std::max(id, o.id);
        return id;
    }
    int countSubD() const
    {
        int n = 0;
        for (const dn::Object& o : doc.objects()) n += ON_SubD::Cast(o.geometry.get()) ? 1 : 0;
        return n;
    }
};

const ON_SubD* subdOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
}

// A panel of nx x ny quads over w x h, bent (a car door's crown) and twisted, so its quads are not flat.
std::unique_ptr<ON_SubD> panel(int nx, int ny, double w, double h, double crown, double twist)
{
    dn::SubDNet net;
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) {
            const double x = w * i / nx, y = h * j / ny;
            const double u = double(i) / nx - 0.5, v = double(j) / ny - 0.5;
            net.pts.push_back(ON_3dPoint(x, y, crown * (1 - 4 * u * u) + twist * u * v * 4 + 0.3 * crown * std::sin(7.0 * u + 3.0 * v)));
        }
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int a = j * (nx + 1) + i;
            net.faces.push_back({a, a + 1, a + nx + 2, a + nx + 1});
        }
    return dn::subdOfNet(net);
}

// Ray from `o` along `d` against triangle a,b,c: the distance, or -1.
double rayTriangle(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector e1 = b - a, e2 = c - a, p = ON_CrossProduct(d, e2);
    const double det = e1 * p;
    if (std::abs(det) < 1e-14) return -1;
    const ON_3dVector t = o - a;
    const double u = (t * p) / det;
    if (u < -1e-9 || u > 1 + 1e-9) return -1;
    const ON_3dVector q = ON_CrossProduct(t, e1);
    const double v = (d * q) / det;
    if (v < -1e-9 || u + v > 1 + 1e-9) return -1;
    const double s = (e2 * q) / det;
    return s > 0 ? s : -1;
}

// The triangles the renderer draws for a mesh (a quad cut from its first corner: 0-1-2, 0-2-3).
std::vector<std::array<ON_3dPoint, 3>> drawnTriangles(const ON_Mesh& m)
{
    std::vector<std::array<ON_3dPoint, 3>> out;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint a = m.Vertex(F.vi[0]), b = m.Vertex(F.vi[1]), c = m.Vertex(F.vi[2]), d = m.Vertex(F.vi[3]);
        out.push_back({a, b, c});
        if (F.IsQuad()) out.push_back({a, c, d});
    }
    return out;
}

}  // namespace

// ---- 6: a new Polyline (and Line, Curve) is left selected, as Circle, Rectangle and Box are; SetObjectName then names it.
TEST(cmdfix2_6_new_curves_left_selected)
{
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 5"));
    CHECK(s.line("Polyline 0,0,0 10,0,0 10,10,0 Enter"));
    const dn::ObjectId pl = s.newest();
    CHECK(s.doc.selected() == std::vector<dn::ObjectId>{pl});
    CHECK(s.line("SetObjectName roof_line"));
    CHECK(s.doc.find(pl)->name == "roof_line");
    for (const char* cmd : {"Line 0,0,0 5,5,0", "Curve 0,0,0 5,0,0 5,5,0 Enter", "InterpCrv 0,0,0 5,0,0 5,5,0 Enter"}) {
        CHECK(s.line(cmd));
        CHECK(s.doc.selected() == std::vector<dn::ObjectId>{s.newest()});
    }
    // Lines (one object a segment): all of them selected.
    const size_t before = s.doc.objects().size();
    CHECK(s.line("Lines 0,0,0 1,0,0 1,1,0 Enter"));
    CHECK(s.doc.objects().size() == before + 2 && s.doc.selected().size() == 2);
}

// ---- 7: Copy with its points on one line makes one copy and ends; Multiple=Yes asks for more.
TEST(cmdfix2_7_copy_one_line)
{
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 5"));
    CHECK(s.line("SelAll"));
    CHECK(s.line("Copy 0,0,0 20,0,0"));  // ends: nothing waits
    CHECK(s.doc.objects().size() == 2);
    // Two targets then Enter on the line: two copies.
    CHECK(s.line("SelNone\nSelLast\nCopy 0,0,0 0,20,0 0,40,0 Enter"));
    CHECK(s.doc.objects().size() == 4);
    // Multiple=Yes: it asks again after the line, until Enter.
    s.said.clear();
    s.player.play(dn::commandFileLines("Copy Multiple=Yes 0,0,0 0,0,20"), "test");
    CHECK(s.run.active() && s.run.runningName() == "Copy");
    CHECK(s.doc.objects().size() == 6);
    s.run.input(dn::Input::typed("0,0,40"));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.doc.objects().size() == 8);
    // Typed one by one (as a person, or send_input): it keeps asking, as before.
    CHECK(s.line("SelLast"));
    s.run.typed("Copy");
    s.run.typed("0,0,0");
    s.run.typed("100,0,0");
    CHECK(s.run.active());
    s.run.typed("200,0,0");
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    // Multiple=No: one copy even when typed one by one.
    CHECK(s.line("SelLast"));
    const size_t n = s.doc.objects().size();
    s.run.typed("Copy");
    s.run.typed("Multiple=No");
    s.run.typed("0,0,0");
    s.run.typed("0,-50,0");
    CHECK(!s.run.active() && s.doc.objects().size() == n + s.doc.selected().size());
}

// ---- 8: SelCrv adds to the selection (as Rhino's Sel commands do) and says so; SelNone first selects only curves.
TEST(cmdfix2_8_selcrv_adds)
{
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 5"));
    const dn::ObjectId box = s.newest();
    CHECK(s.line("Line 0,0,0 10,0,0"));
    const dn::ObjectId line = s.newest();
    s.doc.setSelection({box});
    CHECK(s.line("SelCrv"));
    CHECK(s.doc.selected().size() == 2);
    CHECK(s.saidPart("1 object added to the selection (2 selected in all; SelNone first selects only these)."));
    CHECK(s.line("SelNone\nSelCrv"));
    CHECK(s.doc.selected() == std::vector<dn::ObjectId>{line});
    CHECK(s.saidPart("1 object added to the selection."));
}

// ---- 10: ExtractSubDFaces: picked faces become a SubD of their own; Delete, Separate, the name carried.
TEST(cmdfix2_10_extract_subd_faces)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=4 YFaces=2 ZFaces=2 0,0,0 400,200,0 200"));
    const dn::ObjectId body = s.newest();
    const unsigned all = subdOf(s.doc, body)->FaceCount();
    CHECK(s.line("SelAll\nSetObjectName body\nSetUserText part door"));
    // Delete=No: the box keeps its faces.
    CHECK(s.line("SelSubDRegion Kind=Faces Box=-1,190,-1,401,201,201\nExtractSubDFaces Delete=No"));
    CHECK(s.countSubD() == 2);
    const dn::ObjectId piece = s.newest();
    CHECK(piece != body && subdOf(s.doc, piece) && subdOf(s.doc, piece)->FaceCount() == 8);
    CHECK(subdOf(s.doc, body)->FaceCount() == all);
    CHECK(s.doc.find(piece)->name == "body");
    CHECK(s.doc.find(piece)->userStrings.size() == 1 && s.doc.find(piece)->userStrings[0].second == "door");
    CHECK(s.doc.selected() == std::vector<dn::ObjectId>{piece});
    CHECK(s.doc.subdParts().empty());
    // Delete=Yes (the default): taken out of the box.
    CHECK(s.line("SelNone\nSelSubDRegion Kind=Faces Box=-1,-1,199,401,201,201\nExtractSubDFaces"));
    CHECK(s.countSubD() == 3);
    CHECK(subdOf(s.doc, body)->FaceCount() == all - 8);
    CHECK(subdOf(s.doc, s.newest())->FaceCount() == 8);
    // Separate=Yes: two groups apart, two objects.
    CHECK(s.line("SelNone\nSelSubDRegion Kind=Faces Box=-1,-1,-1,101,201,1\nSelSubDRegion Kind=Faces Box=299,-1,-1,401,201,1 Mode=Add"));
    CHECK(s.doc.subdParts().size() == 4);
    CHECK(s.line("ExtractSubDFaces Separate=Yes"));
    CHECK(s.countSubD() == 5);
    CHECK(subdOf(s.doc, body)->FaceCount() == all - 12);
    // Nothing picked: it asks, and Enter with nothing picked cancels with a reason.
    CHECK(s.line("SelNone"));
    s.run.typed("ExtractSubDFaces");
    CHECK(s.run.active() && (s.run.prompt().subdParts & dn::SubDPickFaces));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.saidPart("No SubD faces picked"));
}

// ---- 11: OffsetSubD on a 100-face panel: timed before (the old fit, measured once here by its cost) and after, and
// Fast=Yes; the wall measured stays even.
TEST(cmdfix2_11_offset_subd_speed)
{
    auto p = panel(10, 10, 1000, 800, 60, 40);
    CHECK(p && p->FaceCount() == 100);
    using clock = std::chrono::steady_clock;
    dn::OffsetMeasure m;
    std::string why;
    auto t0 = clock::now();
    auto fitted = dn::subdOffsetTrue(*p, 2.0, true, &m, &why);
    const double slow = std::chrono::duration<double, std::milli>(clock::now() - t0).count();
    CHECK(fitted && fitted->IsSolid());
    CHECK(m.min > 1.9 && m.max < 2.1);
    dn::OffsetMeasure f;
    t0 = clock::now();
    auto fast = dn::subdOffsetNetOnly(*p, 2.0, true, &f, &why);
    const double quick = std::chrono::duration<double, std::milli>(clock::now() - t0).count();
    CHECK(fast && fast->IsSolid());
    CHECK(f.min > 1.8 && f.max < 2.2);
    std::printf("  OffsetSubD on a 100-face panel, Solid=Yes 2: %.0f ms (wall %s); Fast=Yes %.0f ms (wall %s)\n", slow, m.text().c_str(),
                quick, f.text().c_str());
    CHECK(slow < 6000);  // a guard only (the machine's load moves it): about 0.9 s here, 4.4 to 9.7 s before
    CHECK(quick < 1000);
    // Through the command, Fast=Yes.
    Session s;
    s.doc.add(*p);
    CHECK(s.line("SelAll\nOffsetSubD Solid=Yes Fast=Yes 2"));
    CHECK(s.countSubD() == 2 && s.saidPart("Fast: the control net moved"));
}

// ---- 12: a dark colour given to an object reads dark in Rendered; only the black default layer's becomes light.
TEST(cmdfix2_12_rendered_dark_colour)
{
    const ON_Color nearBlack(30, 30, 32);
    CHECK(dn::renderedFaceColor(nearBlack, ON_Color::Black) == nearBlack);           // the object's own colour
    CHECK(dn::renderedFaceColor(ON_Color::UnsetColor, nearBlack) == nearBlack);      // a dark layer's
    CHECK(dn::renderedFaceColor(ON_Color::UnsetColor, ON_Color::Black) == ON_Color(226, 226, 222));  // the default layer's
    CHECK(dn::renderedFaceColor(ON_Color(200, 30, 30), ON_Color::Black) == ON_Color(200, 30, 30));
}

// ---- 13: a 2 mm shell of a twisted panel, shown flat: seen along any face's normal from outside, the first face hit
// is an outer one (the inner side never shows through).
TEST(cmdfix2_13_thin_shell_flat)
{
    auto p = panel(8, 6, 800, 600, 60, 120);
    std::string why;
    auto shell = dn::subdOffsetNetOnly(*p, 2.0, true, nullptr, &why);
    CHECK(shell != nullptr);
    if (!shell) return;
    // The shell is wound outward (it came out inside out: each side's faces facing into the shell).
    {
        double volume = 0;
        ON_SubDFaceIterator it(*shell);
        for (const ON_SubDFace* f = it.FirstFace(); f; f = it.NextFace())
            for (unsigned i = 1; i + 1 < f->EdgeCount(); ++i)
                volume += (f->Vertex(0)->ControlNetPoint() - ON_3dPoint::Origin) *
                          ON_CrossProduct(f->Vertex(i)->ControlNetPoint() - ON_3dPoint::Origin, f->Vertex(i + 1)->ControlNetPoint() - ON_3dPoint::Origin);
        CHECK(volume > 0);
    }
    shell->SetSubDAppearance(ON_SubDComponentLocation::ControlNet);
    // Rays from 10 mm outside along each drawn triangle's normal, back in: the first hit is the triangle itself (or one
    // at the same depth); a hit nearer the ray's start is the shell's other side come through (10 mm: well over the
    // 2 mm shell, well under the panel's own curl).
    auto throughs = [](const ON_Mesh& m, double sign, int& rays) {
        const auto tris = drawnTriangles(m);
        int bad = 0;
        rays = 0;
        for (const auto& t : tris) {
            ON_3dVector n = sign * ON_CrossProduct(t[1] - t[0], t[2] - t[0]);
            if (!n.Unitize()) continue;
            if (std::abs(n.z) < 0.5) continue;  // the shell's top and bottom, not its thin sides
            const ON_3dPoint from = (t[0] + t[1] + t[2]) / 3.0 + n * 10.0;
            double first = 1e300;
            for (const auto& u : tris)
                if (const double h = rayTriangle(from, -n, u[0], u[1], u[2]); h > 0) first = std::min(first, h);
            ++rays;
            if (first < 10.0 - 0.5) ++bad;
        }
        return bad;
    };
    int rays = 0;
    const int bad = throughs(dn::subdDisplayMesh(*shell), 1, rays);
    std::printf("  thin shell, flat: %d rays, %d see the other side over theirs\n", rays, bad);
    CHECK(rays > 100 && bad == 0);
    // A shell made inside out before the fix (as saved in a file) draws as well: its outside read from its volume.
    dn::SubDNet net = dn::subdNet(*shell);
    for (auto& F : net.faces) std::reverse(F.begin(), F.end());
    auto inverted = dn::subdOfNet(net, shell.get());
    CHECK(inverted != nullptr);
    if (!inverted) return;
    inverted->SetSubDAppearance(ON_SubDComponentLocation::ControlNet);
    const int bad2 = throughs(dn::subdDisplayMesh(*inverted), -1, rays);
    CHECK(rays > 100 && bad2 == 0);
}

// ---- 14: SubDDisplayToggle's flat look survives Save and Open.
TEST(cmdfix2_14_subd_flat_saved)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 10,10,0 10"));
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 20,0,0 30,10,0 10"));
    const dn::ObjectId smooth = s.newest();
    s.doc.setSelection({smooth - 1});
    CHECK(s.line("SubDDisplayToggle"));
    CHECK(!dn::subdShownSmooth(*subdOf(s.doc, smooth - 1)) && dn::subdShownSmooth(*subdOf(s.doc, smooth)));
    const std::string path = (std::filesystem::temp_directory_path() / "dn_cmdfix2_flat.3dm").string();
    std::string err;
    CHECK(dn::write3dm(s.doc, path, &err));
    dn::Document back;
    CHECK(dn::read3dm(back, path, &err));
    int flat = 0, round = 0;
    for (const dn::Object& o : back.objects())
        if (const auto* sd = ON_SubD::Cast(o.geometry.get())) {
            (dn::subdShownSmooth(*sd) ? round : flat) += 1;
            CHECK(o.userStrings.empty());  // the look's key is not user text
        }
    CHECK(flat == 1 && round == 1);
    std::filesystem::remove(path);
}

// ---- 15: ReadCommandFile as a played line (an MCP client's run_command): the file's lines run in its place, then the
// rest; a file that reads itself is stopped. The window's start hook does this (MainWindowToolsFiles.cpp); here a hook
// of the same shape with the file's text at hand.
TEST(cmdfix2_15_read_command_file_line)
{
    Session s;
    s.player.setStartCommand([&](const std::string& name, const std::string& rest) {
        if (name != "ReadCommandFile") return false;
        std::string why;
        if (!s.player.insertLines(dn::commandFileLines("Box 0,0,0 10,10,0 5\nSphere 30,0,0 4\n"), rest, why))
            s.player.refuseLine("ReadCommandFile: " + why);
        return true;
    });
    CHECK(s.line("Point 5,5,5\nReadCommandFile a.cmds\nPoint 6,6,6"));
    CHECK(s.doc.objects().size() == 4);  // the point, the file's box and sphere, the last point
    CHECK(s.saidPart("ReadCommandFile: a.cmds, 2 commands"));
    // A file that reads itself: stopped after 8 reads, saying why.
    Session t;
    t.player.setStartCommand([&](const std::string& name, const std::string& rest) {
        if (name != "ReadCommandFile") return false;
        std::string why;
        if (!t.player.insertLines(dn::commandFileLines("Point 0,0,0\nReadCommandFile self.cmds\n"), rest, why))
            t.player.refuseLine("ReadCommandFile: " + why);
        return true;
    });
    CHECK(!t.line("ReadCommandFile self.cmds"));
    CHECK(t.saidPart("read 8 times already"));
    CHECK(t.doc.objects().size() == 8);
}
