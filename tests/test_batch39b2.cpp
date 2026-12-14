// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39B2 (docs/commands/batch39_plan.md §39B): program and documentation problems AI clients hit in the image-to-model
// scoring run.
//   relations   a stem's whole top face on a revolved shade's flat bottom: the contact is the stem top's area (it was 22.7
//               for 154 mm2: the bottom's middle is a pole of its surface and closest points stopped there)
//   SubD        SubDCylinder's and SubDBox's faces face where the guide says (4 around: diagonals; 6 around: 30, 90 ...)
//   ExtrudeCrv  a standing profile goes along its own plane's normal by the typed distance (in test_extrude.cpp too)
//   picks       picked SubD parts are cleared by clearPointSelection (what select_parts none, Escape and select none use)
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshSubDParts.h"
#include "core/ObjectDesign.h"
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
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    bool saidSomething(const std::string& part) const
    {
        for (const auto& s : said)
            if (s.find(part) != std::string::npos) return true;
        return false;
    }
    dn::ObjectId lastId() const { return doc.objects().back().id; }
};

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// Each face's normal from list_faces, as an angle in the XY plane (degrees, 0..360), for the side faces only.
std::vector<double> sideAngles(const dn::Document& doc, dn::ObjectId id)
{
    std::vector<double> out;
    const dn::Info rows = dn::listMeshSubDParts(doc, *doc.find(id), dn::PartKind::Face);
    const dn::Info* list = rows.get("faces");
    if (!list) list = rows.get("rows");
    if (!list) return out;
    for (const dn::Info& r : list->list) {
        const dn::Info* n = r.get("normal");
        if (!n || n->list.size() != 3) continue;
        const double x = n->list[0].number, y = n->list[1].number, z = n->list[2].number;
        if (std::abs(z) > 0.2) continue;  // caps and the faces next to them that lean
        double a = std::atan2(y, x) * 180 / ON_PI;
        if (a < 0) a += 360;
        out.push_back(a);
    }
    return out;
}

bool hasAngle(const std::vector<double>& v, double want)
{
    for (double a : v)
        if (std::abs(a - want) < 0.5 || std::abs(a - want - 360) < 0.5 || std::abs(a - want + 360) < 0.5) return true;
    return false;
}

}  // namespace

// A lamp's stem (cylinder radius 7, top area 153.94) under a shade made by revolving a closed profile whose bottom runs
// from the axis out: the shade's bottom face is a revolved disc, its middle a pole of the surface.
TEST(b39b2_relations_contact_on_revolved_disc)
{
    for (const char* shadeLine : {"Polyline 0,0,100 60,0,100 30,0,180 0,0,180 Close", "Polyline 0,0,100 220,0,100 90,0,260 0,0,260 Close"}) {
        Session s;
        CHECK(s.line("Cylinder 0,0,0 7 100"));
        const dn::ObjectId stem = s.lastId();
        CHECK(s.line(shadeLine));
        const dn::ObjectId profile = s.lastId();
        s.doc.setSelection({profile});
        CHECK(s.line("Revolve 0,0,0 0,0,1 360"));
        const dn::ObjectId shade = s.lastId();
        CHECK(shade != profile && ON_Brep::Cast(s.doc.find(shade)->geometry.get()));
        const dn::Info r = dn::relations(s.doc, {stem, shade}, 0.01);
        const dn::Info* pairs = r.get("pairs");
        CHECK(pairs && pairs->list.size() == 1);
        double area = 0;
        if (pairs && pairs->list.size() == 1)
            if (const dn::Info* c = pairs->list[0].get("contacts"))
                for (const dn::Info& x : c->list)
                    if (const dn::Info* a = x.get("area")) area = std::max(area, a->number);
        std::printf("  stem top on the shade's bottom (%s): contact area %.2f (stem top %.2f)\n", shadeLine, area, ON_PI * 49);
        CHECK(std::abs(area - ON_PI * 49) < 0.03 * ON_PI * 49);
    }
}

// The guide says where SubDCylinder's side faces face: vertices at 0, 360/n, ... degrees from +X (the construction
// plane's X), so each face's middle is half a step on: 4 around faces 45, 135 ... (the diagonals), 6 around 30, 90 ...,
// 8 around 22.5, 67.5 ... SubDBox's faces are square to the axes.
TEST(b39b2_subd_cylinder_face_directions)
{
    for (int n : {4, 6, 8}) {
        Session s;
        CHECK(s.line("SubDCylinder AroundFaces=" + std::to_string(n) + " VerticalFaces=2 Caps=Yes 0,0,0 30 40"));
        const std::vector<double> a = sideAngles(s.doc, s.lastId());
        // Only the two rims creased (n edges each): before, 3- and 4-around sides had their upright edges creased too, and
        // 6 around some of them (the side faces exactly 60 degrees apart), which pulled the hexagon out of shape.
        int creased = 0;
        const dn::Info edges = dn::listMeshSubDParts(s.doc, *s.doc.find(s.lastId()), dn::PartKind::Edge);
        if (const dn::Info* l = edges.get("edges"))
            for (const dn::Info& e : l->list)
                if (const dn::Info* c = e.get("creased"); c && c->flag) ++creased;
        CHECK(creased == 2 * n);
        CHECK(int(a.size()) == 2 * n);
        for (int k = 0; k < n; ++k) CHECK(hasAngle(a, (k + 0.5) * 360.0 / n));
        std::printf("  SubDCylinder %d around: side faces at", n);
        for (double x : a) std::printf(" %.1f", x);
        std::printf("\n");
    }
    Session b;
    CHECK(b.line("SubDBox XFaces=2 YFaces=2 ZFaces=1 0,0,0 20,10,0 8"));
    const std::vector<double> a = sideAngles(b.doc, b.lastId());
    for (double want : {0.0, 90.0, 180.0, 270.0}) CHECK(hasAngle(a, want));
}

// Picked SubD parts: clearPointSelection drops them (select_parts mode=none, faces=[], Escape and select mode=none
// call it in the window: MainWindow::clearPickedParts).
TEST(b39b2_subd_picks_cleared)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 20,20,0 20"));
    const dn::ObjectId id = s.lastId();
    const dn::PartsPicked p = dn::selectMeshSubDParts(s.doc, nullptr, id, {0, 1}, dn::PartKind::Face, "set");
    CHECK(p.why.empty() && s.doc.hasSubDParts());
    s.doc.clearSelection();  // the objects' selection alone keeps them (Escape used only this before)
    CHECK(s.doc.hasSubDParts());
    s.doc.clearPointSelection();
    CHECK(!s.doc.hasSubDParts());
}
