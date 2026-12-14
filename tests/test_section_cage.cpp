// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGE (docs/commands/section_cage.md): the cage from a table of sections (core/SectionCage.h), its command and
// node, its history; replayable records (a mesh or SubD made from data as MeshFromData, Crease on picked edges as SelID
// with the parts).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include "core/ActionLog.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/MeshSubDParts.h"
#include "core/SectionCage.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

namespace {

// The worked example of the guide: a 6-station by 7-point half body (length along x, half on y >= 0, up z), from the
// roof's centre round to the floor's centre.
std::string table6x7()
{
    // As get_guide base_surface's worked example (points: roof centre, roof edge, shoulder, widest side, lower side, sill,
    // floor centre).
    return "0:0,520;420,510;640,470;700,350;690,220;520,160;0,160/450:0,700;520,690;760,640;800,450;790,250;640,170;0,170/"
           "1350:0,860;560,850;790,800;830,480;820,260;680,160;0,160/2700:0,1350;560,1320;790,820;840,490;830,260;690,160;0,160/"
           "3600:0,1120;540,1090;780,830;820,480;800,260;660,170;0,170/4300:0,900;460,880;680,800;720,520;700,300;520,200;0,200";
}

dn::CageSpec spec6x7()
{
    dn::CageSpec s;
    std::string why;
    CHECK(dn::cageOption(s, "Table", table6x7(), why));
    return s;
}

bool symmetric(const dn::SubDNet& net, int across)
{
    std::multiset<std::tuple<long, long, long>> a, b;
    for (const auto& p : net.pts) {
        a.insert({std::lround(p.x * 100), std::lround(p.y * 100), std::lround(p.z * 100)});
        ON_3dPoint q = p;
        q[across] = -q[across];
        b.insert({std::lround(q.x * 100), std::lround(q.y * 100), std::lround(q.z * 100)});
    }
    return a == b;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    dn::ActionRecorder rec{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        run.setActionTap({[this](const std::string& n, const std::string& a, const std::vector<std::pair<std::string, std::string>>& h) {
                              rec.commandStarted(n, a, h);
                          },
                          [this](const dn::Input& in, const dn::Prompt& p) { rec.commandInput(in, p); },
                          [this](const std::string& n, bool f) { rec.commandEnded(n, f); }});
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    std::string lines() const
    {
        std::string s;
        for (const auto& l : rec.lines()) s += l.macroLine() + "\n";
        return s;
    }
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o && o->geometry ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
    dn::ObjectId last() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
};

std::string userText(const dn::Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

}  // namespace

// Counts, quads only, closed, the seam welded on the plane, caps as quad patches with no point of more than 5 edges.
TEST(cage_counts_quads_closed_mirror)
{
    const dn::CageResult r = dn::sectionCage(spec6x7());
    if (!r.subd) std::printf("  %s\n", r.why.c_str());
    CHECK(r.subd != nullptr);
    if (!r.subd) return;
    // Round each station: 7 + 5 mirrored = 12; 5 gaps x 12 = 60 tube faces; each cap 2 x (6 - 2) = 8.
    CHECK(r.faces == 76);
    CHECK(r.quads == r.faces);
    CHECK(r.net.pts.size() == 6 * 12 + 2 * 3);
    CHECK(r.closed);
    CHECK(r.openEdges == 0);
    CHECK(symmetric(r.net, 1));
    // The seam: points on y = 0 are shared (no doubles).
    std::set<std::tuple<long, long, long>> seam;
    int onPlane = 0;
    for (const auto& p : r.net.pts)
        if (std::abs(p.y) < 1e-9) ++onPlane, seam.insert({std::lround(p.x), 0, std::lround(p.z)});
    CHECK(int(seam.size()) == onPlane);
    // Caps: never a fan.
    CHECK(r.capMaxValence <= 5);
    CHECK(r.maxValence <= 5);
    CHECK(r.capPoles == 8);  // valence 3 at each cap's four corners
    CHECK(r.poles == 8);
    // Faces turned out: the SubD's volume is positive.
    double vol = 0;
    for (const auto& F : r.net.faces)
        for (size_t t = 1; t + 1 < F.size(); ++t)
            vol += ON_DotProduct(ON_3dVector(r.net.pts[size_t(F[0])]), ON_CrossProduct(ON_3dVector(r.net.pts[size_t(F[t])]), ON_3dVector(r.net.pts[size_t(F[t + 1])])));
    CHECK(vol > 0);
}

// The half alone (Mirror=No), an open bottom with and without CloseBottom, closed loops, and differing counts.
TEST(cage_half_open_bottom_loops_counts)
{
    dn::CageSpec s = spec6x7();
    s.mirror = false;
    dn::CageResult h = dn::sectionCage(s);
    CHECK(h.subd && h.quads == h.faces);
    bool oneSide = true;
    for (const auto& p : h.net.pts) oneSide = oneSide && p.y >= -1e-9;
    CHECK(oneSide);
    CHECK(h.openEdges > 0);
    CHECK(dn::halfModelPlanes(h.net)[1]);
    CHECK(h.faces == 38);

    // An open bottom: the last point off the plane (a sill).
    std::string why;
    dn::CageSpec o;
    CHECK(dn::cageOption(o, "Table", "0:0,500;400,450;600,200/1000:0,600;450,550;650,200/2000:0,500;400,450;600,200", why));
    dn::CageResult open = dn::sectionCage(o);
    CHECK(open.subd && open.quads == open.faces && !open.closed);
    CHECK(open.capMaxValence <= 5);
    o.closeBottom = true;
    dn::CageResult closed = dn::sectionCage(o);
    if (!closed.closed) std::printf("  closed=%d open=%d faces=%d quads=%d why=%s notes=%s\n", int(closed.closed), closed.openEdges, closed.faces, closed.quads, closed.why.c_str(), closed.notes.c_str());
    CHECK(closed.subd && closed.closed && closed.quads == closed.faces);
    CHECK(closed.points > 3);
    CHECK(closed.notes.find("bottom closed") != std::string::npos);

    // Closed loops (no mirror), an even count round.
    dn::CageSpec l;
    l.closedLoops = true;
    CHECK(dn::cageOption(l, "Table", "0:0,10;10,0;0,-10;-10,0/10:0,12;12,0;0,-12;-12,0/20:0,9;9,0;0,-9;-9,0", why));
    dn::CageResult loops = dn::sectionCage(l);
    CHECK(loops.subd && loops.closed && loops.quads == loops.faces);

    // Different counts: said clearly, then resampled on request.
    dn::CageSpec d;
    CHECK(dn::cageOption(d, "Table", "0:0,500;400,450;600,200;0,0/1000:0,600;300,580;450,550;650,200;0,0", why));
    dn::CageResult bad = dn::sectionCage(d);
    CHECK(!bad.subd && bad.why.find("station 0: 4") != std::string::npos && bad.why.find("Resample=Yes") != std::string::npos);
    d.resample = true;
    d.points = 6;
    dn::CageResult good = dn::sectionCage(d);
    CHECK(good.subd && good.points == 6 && good.closed);
}

// Creases by name: the lengthwise shoulder and the scuttle ring, as creased edges and named loops.
TEST(cage_creases_by_name)
{
    dn::CageSpec s = spec6x7();
    std::string why;
    CHECK(dn::cageOption(s, "Crease", "shoulder@p2,scuttle@s1:p0-2", why));
    const dn::CageResult r = dn::sectionCage(s);
    CHECK(r.subd != nullptr);
    if (!r.subd) return;
    CHECK(r.loops.count("shoulder") && r.loops.count("scuttle"));
    CHECK(r.loops.at("shoulder").edges.size() == 10);  // 5 gaps, both sides
    CHECK(r.loops.at("scuttle").edges.size() == 4);    // points 0-2 at station 1, both sides
    CHECK(r.net.creases.size() == 14);
    // The SubD has them creased.
    int creased = 0;
    ON_SubDEdgeIterator it(*r.subd);
    for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge()) creased += e->IsCrease() && e->FaceCount() == 2;
    CHECK(creased == 14);
    // A bad name or index is refused in words.
    dn::CageSpec b = spec6x7();
    CHECK(dn::cageOption(b, "Crease", "x@p9", why));
    CHECK(!dn::sectionCage(b).subd);
    CHECK(!dn::cageOption(b, "Crease", "shoulder", why) && !why.empty());
}

// Recesses (wheel wells) and an opening with a flange, as rectangles of the table's faces.
TEST(cage_recess_and_opening)
{
    dn::CageSpec s = spec6x7();
    std::string why;
    CHECK(dn::cageOption(s, "Recess", "wheel_f@s1-2:p3-5:d60:round,wheel_r@s3-4:p3-5:d60:round", why));
    const dn::CageResult r = dn::sectionCage(s);
    if (!r.subd) std::printf("  %s\n", r.why.c_str());
    CHECK(r.subd != nullptr);
    if (!r.subd) return;
    CHECK(r.closed && r.quads == r.faces);
    CHECK(r.faces > 76);
    CHECK(r.loops.count("wheel_f.rim") && r.loops.count("wheel_r.rim"));
    CHECK(symmetric(r.net, 1));
    // The recess floor lies inside the skin: some point nearer the middle than the wheel well's rim.
    double inner = 1e9;
    for (const auto& p : r.net.pts)
        if (p.x > 600 && p.x < 1200 && p.z > 200 && p.z < 450) inner = std::min(inner, std::abs(p.y));
    CHECK(inner < 760);
    CHECK(r.capMaxValence <= 5);

    dn::CageSpec o = spec6x7();
    CHECK(dn::cageOption(o, "Opening", "arch@s3-4:p4-6:d40", why));
    const dn::CageResult a = dn::sectionCage(o);
    CHECK(a.subd && !a.closed && a.openEdges > 0);
    CHECK(a.loops.count("arch.rim"));
    // A rectangle off the table is refused.
    CHECK(dn::cageOption(o, "Recess", "x@s4-9:p0-1", why));
    CHECK(!dn::sectionCage(o).subd);
}

// The command: made, kept on the object, named loops as FormHandle sets, history values, an edit of one station in
// place, and the action line (its whole spec) replayed on a fresh document.
TEST(cage_command_history_edit_replay)
{
    const auto dir = std::filesystem::temp_directory_path() / "dn_cage_test";
    std::filesystem::create_directories(dir);
    const auto file = dir / "cage.json";
    {
        std::ofstream f(file);
        f << R"({"axis": "x", "mirror": true, "cap": "both",
                 "stations": [{"at": 0, "points": [[0, 500], [400, 450], [600, 200], [0, 0]]},
                              {"at": 1000, "points": [[0, 600], [450, 550], [650, 200], [0, 0]]},
                              {"at": 2000, "points": [[0, 500], [400, 450], [600, 200], [0, 0]]}],
                 "creases": [{"name": "shoulder", "point": 1}],
                 "openings": [{"name": "well", "kind": "recess", "stations": [0, 1], "points": [1, 2], "depth": 50}]})";
    }
    Session s;
    CHECK(s.line("SectionCage File=" + file.string()));
    const dn::ObjectId id = s.last();
    const ON_SubD* c = s.subd(id);
    CHECK(c != nullptr);
    if (!c) {
        std::printf("%s", s.said.c_str());
        return;
    }
    const dn::Object* o = s.doc.find(id);
    CHECK(userText(*o, "SectionCage").find("Table=0:0,500;") != std::string::npos);
    CHECK(!userText(*o, "base.handle.shoulder").empty());
    CHECK(!userText(*o, "cage.loop.shoulder").empty());
    CHECK(dn::historyOf(*o) != nullptr);
    const unsigned faces0 = c->FaceCount();
    // The action line is the whole spec, not the file.
    const std::string lines = s.lines();
    CHECK(lines.find("SectionCage Axis=X") != std::string::npos);
    CHECK(lines.find("File=") == std::string::npos);
    CHECK(lines.find("Recess=well@s0-1:p1-2:d50") != std::string::npos);
    // Replayed on a fresh document: the same cage.
    {
        Session p;
        CHECK(p.line(lines));
        const ON_SubD* q = p.subd(p.last());
        CHECK(q && q->FaceCount() == faces0 && q->VertexCount() == c->VertexCount());
    }
    // set_history_value: a station moved along the axis, the recess deeper.
    auto maxX = [](const ON_SubD& d) {
        double m = -1e9;
        ON_SubDVertexIterator vi(d);
        for (const ON_SubDVertex* v = vi.FirstVertex(); v; v = vi.NextVertex()) m = std::max(m, v->ControlNetPoint().x);
        return m;
    };
    const double x0 = maxX(*c);
    std::string why;
    CHECK(dn::setHistoryValue(s.doc, id, "s2.at", 2600, &why) == 1);
    c = s.subd(id);
    CHECK(c && maxX(*c) > x0 + 500);
    CHECK(dn::setHistoryValue(s.doc, id, "recess.well.depth", 120, &why) == 1);
    // One station edited in place: the id kept, the station higher.
    CHECK(s.line("SectionCage Id=" + std::to_string(id) + " Station=1 Move=0,100"));
    c = s.subd(id);
    CHECK(c && s.doc.objects().size() == 1);
    double top = -1e9;
    ON_SubDVertexIterator it(*c);
    for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) top = std::max(top, v->ControlNetPoint().z);
    CHECK(std::abs(top - 700) < 1e-6);
    // Card CAGE2: the action is the edit itself (a replay after a generator's re-run changes the new table the same way).
    CHECK(s.lines().find("SectionCage Id=" + std::to_string(id) + " Station=1 Move=0,100") != std::string::npos);
    std::filesystem::remove_all(dir);
}

// Curves picked as the stations: the cage follows them when one moves (history).
TEST(cage_from_curves_follows)
{
    Session s;
    std::vector<dn::ObjectId> curves;
    for (double x : {0.0, 1000.0, 2000.0}) {
        ON_Polyline pl;
        for (const auto& [y, z] : std::vector<std::pair<double, double>>{{0, 500}, {400, 450}, {600, 200}, {0, 0}}) pl.Append(ON_3dPoint(x, y, z));
        curves.push_back(s.doc.add(ON_PolylineCurve(pl)));
    }
    s.doc.setSelection({curves[2], curves[0], curves[1]});
    CHECK(s.line("SectionCage"));
    const dn::ObjectId id = s.last();
    const ON_SubD* c = s.subd(id);
    CHECK(c && c->FaceCount() == 2 * 6 + 2 * 2);
    const dn::HistoryRecord* r = dn::historyOf(*s.doc.find(id));
    CHECK(r && r->parents.size() == 3);
    // The middle curve raised: the cage follows.
    ON_Xform up = ON_Xform::TranslationTransformation(0, 0, 200);
    std::unique_ptr<ON_Geometry> moved(s.doc.find(curves[1])->geometry->Duplicate());
    moved->Transform(up);
    s.doc.beginUndo("move");
    s.doc.replace(curves[1], *moved);
    s.doc.endUndo();
    c = s.subd(id);
    double top = -1e9;
    ON_SubDVertexIterator it(*c);
    for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) top = std::max(top, v->ControlNetPoint().z);
    CHECK(std::abs(top - 700) < 1e-6);
}

// Replayable records: Crease on edges picked before it (SelID with the parts, then Crease), and a SubD made from data
// outside any command (MeshFromData).
TEST(cage_records_replay)
{
    Session s;
    CHECK(s.line("SectionCage Table=" + table6x7()));
    const dn::ObjectId id = s.last();
    const ON_SubD* c = s.subd(id);
    CHECK(c != nullptr);
    if (!c) return;
    // Edges picked (as select_parts picks them), then Crease with no words.
    const dn::SubDNumbering num = dn::subdNumbering(*c);
    std::vector<dn::SubDPart> parts;
    for (int e : {3, 7, 11}) parts.push_back({id, dn::SubDPartEdge, num.idOf(dn::PartKind::Edge, e)});
    s.doc.setSubDParts(parts);
    CHECK(s.line("Crease"));
    const std::string lines = s.lines();
    CHECK(lines.find("SelID #" + std::to_string(id) + "/e11+#" + std::to_string(id) + "/e3+#" + std::to_string(id) + "/e7") != std::string::npos);
    {
        Session p;
        CHECK(p.line(lines));
        const ON_SubD* q = p.subd(p.last());
        CHECK(q != nullptr);
        if (q) CHECK(dn::subdNet(*q).creases == dn::subdNet(*s.subd(id)).creases);
        CHECK(dn::subdNet(*s.subd(id)).creases.size() == 3);
    }
    // Picked while Crease waits (send_input part= / a click), then Enter: the parts word before the Enter.
    {
        Session h;
        CHECK(h.line("SectionCage Table=" + table6x7()));
        const dn::ObjectId hid = h.last();
        h.run.start("Crease");
        const dn::SubDNumbering n2 = dn::subdNumbering(*h.subd(hid));
        h.doc.setSubDParts({{hid, dn::SubDPartEdge, n2.idOf(dn::PartKind::Edge, 5)}});
        h.run.input(dn::Input::enter());
        CHECK(!h.run.active());
        CHECK(h.lines().find("Crease #" + std::to_string(hid) + "/e5 Enter") != std::string::npos);
        Session p;
        CHECK(p.line(h.lines()));
        CHECK(dn::subdNet(*p.subd(p.last())).creases.size() == 1);
    }
    // A SubD added from data (as run_code's dn.mesh + its SubD do): written as MeshFromData, made again the same.
    {
        Session h;
        dn::CageSpec sp = spec6x7();
        std::string why;
        CHECK(dn::cageOption(sp, "Crease", "belt@p3", why));
        auto made = dn::sectionCage(sp);
        h.rec.resync();
        h.doc.beginUndo("[AI] code: mesh");
        h.doc.add(*made.subd);
        h.doc.endUndo();
        h.rec.flush();
        const std::string l = h.lines();
        CHECK(l.rfind("MeshFromData SubD=Yes Vertices=", 0) == 0);
        CHECK(l.find("no command form") == std::string::npos);
        Session p;
        CHECK(p.line(l));
        const ON_SubD* q = p.subd(p.last());
        CHECK(q && q->FaceCount() == made.subd->FaceCount());
        if (q) CHECK(dn::subdNet(*q).creases.size() == made.net.creases.size());
    }
}

// The node: a table made a cage, with its face and pole counts.
TEST(cage_node)
{
    using namespace dn::nodes;
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    ctx.model = &model;
    const NodeId n = g.add("subd.section_cage");
    CHECK(n != 0);
    g.setValue(n, "Table", Data{Value::text(table6x7())});
    g.setValue(n, "Creases", Data{Value::text("shoulder@p2")});
    ev.runAll(ctx);
    const NodeState* st = g.state(n);
    const NodeKind* k = g.kindOf(n);
    CHECK(st && k);
    if (!st || !k) return;
    const int fo = k->outputIndex("Faces"), so = k->outputIndex("SubD");
    CHECK(fo >= 0 && so >= 0 && size_t(fo) < st->outputs.size());
    const Data& faces = st->outputs[size_t(fo)];
    CHECK(faces.size() == 1 && faces[0].asInteger() && *faces[0].asInteger() == 76);
    const Data& sd = st->outputs[size_t(so)];
    CHECK(sd.size() == 1 && sd[0].asGeometry());
    CHECK(!kindDescription("subd.section_cage").empty());
}
