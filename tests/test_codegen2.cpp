// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CODEGEN2 (docs/commands/code_generators.md, "CODEGEN2 完成"): the core's side, without a script engine.
//   - lasting part words: a SectionCage named loop (whole, or a share of its line), a part found again by where it was
//     (refused when nothing is clearly there), a polysurface's edge by its lasting name (refused when gone);
//   - SelID #n Name: the id when it is that object, else the one object of that name, else refused;
//   - SectionCage Crease=NAME@pN:soft names a loop without creasing it;
//   - check clearance with hidden curves among the ids returns, with a time limit inside.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include "core/ActionLog.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshSubDParts.h"
#include "core/ModelCheck.h"
#include "core/SubDNet.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Lines {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Lines()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    dn::ObjectId last() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o && o->geometry ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
    std::string text(dn::ObjectId id, const std::string& key) const
    {
        if (const dn::Object* o = doc.find(id))
            for (const auto& [k, v] : o->userStrings)
                if (k == key) return v;
        return {};
    }
};

// A half body of n stations, 7 points each (the code tests' generator, written out here as a line).
std::string cageLine(int n, double length = 4000)
{
    std::string table;
    for (int i = 0; i < n; ++i) {
        const double x = length * i / (n - 1), r = 1000 + 300 * std::sin(3.14159 * i / (n - 1));
        char b[400];
        std::snprintf(b, sizeof b, "%s%.1f:0,%.1f;%.1f,%.1f;%.1f,%.1f;%.1f,%.1f;%.1f,%.1f;%.1f,%.1f;0,150", i ? "/" : "", x, r, 0.6 * r, 0.98 * r, 0.9 * r,
                      0.6 * r, r, 0.35 * r, 0.98 * r, 0.2 * r, 0.8 * r, 0.12 * r);
        table += b;
    }
    return "SectionCage Axis=X Mirror=Yes Cap=Both Crease=shoulder@p2,belt@p4:soft Table=" + table;
}

std::vector<int> edgesOf(const std::string& list)
{
    std::vector<int> out;
    std::string cur;
    for (char c : list + ",") {
        if (c == ',') {
            if (!cur.empty()) out.push_back(std::atoi(cur.c_str()));
            cur.clear();
        } else {
            cur += c;
        }
    }
    return out;
}

bool creased(const ON_SubD& s, int edge)
{
    const dn::SubDNumbering num = dn::subdNumbering(s);
    return num.net.isCrease(num.edges[size_t(edge)].first, num.edges[size_t(edge)].second);
}

}  // namespace

// Crease=NAME@pN:soft: the loop is named (its edges in cage.loop.NAME) but not creased; the word written back keeps it.
TEST(codegen2_cage_soft_loop)
{
    Lines s;
    CHECK(s.line(cageLine(6)));
    const dn::ObjectId id = s.last();
    const ON_SubD* c = s.subd(id);
    CHECK(c != nullptr);
    const std::vector<int> belt = edgesOf(s.text(id, "cage.loop.belt")), shoulder = edgesOf(s.text(id, "cage.loop.shoulder"));
    CHECK(!belt.empty() && !shoulder.empty());
    bool anyBelt = false, allShoulder = true;
    for (int e : belt) anyBelt = anyBelt || creased(*c, e);
    for (int e : shoulder) allShoulder = allShoulder && creased(*c, e);
    CHECK(!anyBelt && allShoulder);
    CHECK(s.text(id, "SectionCage").find("belt@p4:soft") != std::string::npos);
}

// Lasting part words for a SubD: the named loops picked whole and in part, the rest by place; read back on a cage with
// more stations they pick the same named loops; a place where nothing is now is refused, never another part.
TEST(codegen2_lasting_subd_words)
{
    Lines s;
    CHECK(s.line(cageLine(6)));
    const dn::ObjectId id = s.last();
    const std::vector<int> belt = edgesOf(s.text(id, "cage.loop.belt"));
    const dn::SubDNumbering num = dn::subdNumbering(*s.subd(id));
    std::vector<dn::SubDPart> parts;
    for (int e : belt) parts.push_back({id, dn::SubDPartEdge, num.idOf(dn::PartKind::Edge, e)});
    // and one edge on no loop
    const std::vector<int> shoulder = edgesOf(s.text(id, "cage.loop.shoulder"));
    int lone = -1;
    for (int e = 0; e < num.count(dn::PartKind::Edge) && lone < 0; ++e)
        if (std::find(belt.begin(), belt.end(), e) == belt.end() && std::find(shoulder.begin(), shoulder.end(), e) == shoulder.end()) lone = e;
    CHECK(lone >= 0);
    s.doc.setSubDParts(parts);
    const std::string whole = dn::lastingSubDPartsWord(s.doc);
    std::printf("    whole loop: %s\n", whole.c_str());
    CHECK(whole == "#" + std::to_string(id) + "/loop:belt");
    // A part of the lines (one each side, mirrored): the belt's edges in the first half of the length (2 spans of 5).
    parts.clear();
    for (int e : belt) {
        const auto [p, q] = num.edges[size_t(e)];
        if ((num.net.pts[size_t(p)].x + num.net.pts[size_t(q)].x) / 2 < 2000) parts.push_back({id, dn::SubDPartEdge, num.idOf(dn::PartKind::Edge, e)});
    }
    s.doc.setSubDParts(parts);
    const std::string half = dn::lastingSubDPartsWord(s.doc);
    std::printf("    part of a loop: %s\n", half.c_str());
    CHECK(half == "#" + std::to_string(id) + "/loop:belt:0-0.4");
    // One side only: the line's number with it.
    std::vector<dn::SubDPart> oneSide;
    for (const auto& p : parts) {
        const auto [a, b] = num.edges[size_t(num.indexOf(p))];
        if (num.net.pts[size_t(a)].y + num.net.pts[size_t(b)].y > 0) oneSide.push_back(p);
    }
    s.doc.setSubDParts(oneSide);
    const std::string side = dn::lastingSubDPartsWord(s.doc);
    std::printf("    one side: %s\n", side.c_str());
    CHECK(side == "#" + std::to_string(id) + "/loop:belt:0-0.4:c1");
    // The lone edge by place.
    s.doc.setSubDParts({{id, dn::SubDPartEdge, num.idOf(dn::PartKind::Edge, lone)}});
    const std::string place = dn::lastingSubDPartsWord(s.doc);
    std::printf("    by place: %s\n", place.c_str());
    CHECK(place.find("/e" + std::to_string(lone) + "~") != std::string::npos);
    std::string why;
    auto back = dn::subdPartsOfWord(place, s.doc, why);
    CHECK(why.empty() && back.size() == 1 && num.indexOf(back[0]) == lone);
    CHECK(dn::subdPartsOfWord(side, s.doc, why).size() == 2 && why.empty());
    // The same words on a cage of 8 stations (the object made again in place: its id kept, its loops named again).
    Lines t;
    CHECK(t.line(cageLine(8)));
    const dn::ObjectId id8 = t.last();
    const std::string w8 = "#" + std::to_string(id8);
    why.clear();
    auto loop8 = dn::subdPartsOfWord(w8 + "/loop:belt", t.doc, why);
    const std::vector<int> belt8 = edgesOf(t.text(id8, "cage.loop.belt"));
    CHECK(why.empty() && loop8.size() == belt8.size() && belt8.size() > belt.size());
    auto half8 = dn::subdPartsOfWord(w8 + half.substr(half.find('/')), t.doc, why);
    CHECK(why.empty() && half8.size() == 2 * 3);  // of 7 spans each side, the 3 whose middles are within 0.4
    CHECK(dn::subdPartsOfWord(w8 + side.substr(side.find('/')), t.doc, why).size() == 3);
    // A loop that is not there, a place where nothing is: refused with the reason.
    CHECK(dn::subdPartsOfWord(w8 + "/loop:roof", t.doc, why).empty() && why.find("loop roof no longer exists") != std::string::npos &&
          why.find("belt") != std::string::npos);
    CHECK(dn::subdPartsOfWord(w8 + "/e12~0.5,0.5,0.5", t.doc, why).empty() && why.find("edge e12 no longer exists after the change") != std::string::npos);
    std::printf("    refused: %s\n", why.c_str());
    // SelID with such a word stops the lines (the command after would run on other parts).
    CHECK(!t.line("SelID " + w8 + "/e12~0.5,0.5,0.5\nCrease"));
    CHECK(t.said.find("no longer exists after the change") != std::string::npos);
}

// A polysurface's edge by its lasting name: picked at a prompt for edges; a name that is gone is refused.
TEST(codegen2_lasting_brep_names)
{
    Lines s;
    CHECK(s.line("Box 0,0,0 100,60,0 40"));
    const dn::ObjectId id = s.last();
    const std::string w = dn::lastingPartWord(s.doc, id, 'e', 0);
    std::printf("    edge 0: %s\n", w.c_str());
    CHECK(w.rfind("#" + std::to_string(id) + "/e:", 0) == 0 && w.find('|') != std::string::npos);
    dn::Prompt p;
    p.pickEdges = true;
    auto picked = dn::pickWord(w, p, s.doc);
    CHECK(picked && picked->error.empty() && picked->input && picked->input->part == 0);
    auto gone = dn::pickWord("#" + std::to_string(id) + "/e:hole9.wall|top", p, s.doc);
    CHECK(gone && gone->error.find("no longer exists after the change") != std::string::npos);
    const std::string f = dn::lastingPartWord(s.doc, id, 'f', 0);
    CHECK(f.rfind("#" + std::to_string(id) + "/f:", 0) == 0);
}

// SelID #n Name: #n when it is the object of that name; else the one object of that name; several: refused.
TEST(codegen2_selid_name_unique)
{
    Lines s;
    CHECK(s.line("Box 0,0,0 10,10,0 10\nBox 20,0,0 30,10,0 10\nBox 40,0,0 50,10,0 10"));
    const dn::ObjectId a = s.doc.objects()[0].id, b = s.doc.objects()[1].id, c = s.doc.objects()[2].id;
    s.doc.setObjectName(a, "Wall A");
    s.doc.setObjectName(b, "Wall B");
    CHECK(s.line("SelNone\nSelID #" + std::to_string(a) + " \"Wall A\""));
    CHECK(s.doc.selected() == std::vector<dn::ObjectId>{a});
    // The number fell on another object (a replay elsewhere): the one named so.
    CHECK(s.line("SelNone\nSelID #" + std::to_string(c) + " \"Wall B\""));
    CHECK(s.doc.selected() == std::vector<dn::ObjectId>{b});
    // Two of that name and #n not one of them: refused, nothing picked, the lines stop.
    s.doc.setObjectName(c, "Wall B");
    s.doc.setObjectName(a, "Other");
    CHECK(!s.line("SelNone\nSelID #" + std::to_string(a) + " \"Wall B\"\nMove 0,0,0 0,0,5"));
    CHECK(s.doc.selected().empty() && s.said.find("2 objects have that name") != std::string::npos);
    // Two of that name, #n one of them: #n.
    CHECK(s.line("SelNone\nSelID #" + std::to_string(c) + " \"Wall B\""));
    CHECK(s.doc.selected() == std::vector<dn::ObjectId>{c});
}

// Card CAGE's known bug: check clearance with hidden curves among the ids hung. It returns, quickly, with the curves'
// pairs measured or said to be skipped.
TEST(check_clearance_hidden_curves_returns)
{
    Lines s;
    CHECK(s.line(cageLine(13)));
    const dn::ObjectId cage = s.last();
    std::vector<dn::ObjectId> ids{cage};
    for (int i = 0; i < 6; ++i) {
        const double x = 300.0 * i;
        CHECK(s.line("InterpCrv " + std::to_string(x) + ",0,0 " + std::to_string(x) + ",600,500 " + std::to_string(x) + ",900,1000 " + std::to_string(x) +
                     ",0,1300 Enter"));
        ids.push_back(s.last());
    }
    CHECK(s.line("Cylinder 800,-1200,0 350 300\nCylinder 3000,-1200,0 350 300"));
    ids.push_back(s.last() - 1);
    ids.push_back(s.last());
    for (size_t i = 1; i <= 6; ++i) s.doc.setState(ids[i], true, false);  // the curves hidden
    dn::CheckRequest q;
    q.ids = ids;
    q.checks = {"clearance"};
    const auto t0 = std::chrono::steady_clock::now();
    const dn::Info r = dn::runChecks(s.doc, q);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    clearance over %zu ids: %.2f s\n", ids.size(), took);
    CHECK(took < 30);
    const dn::Info* rows = r.get("results");
    CHECK(rows && !rows->list.empty());
    if (const dn::Info* f = r.get("failed"))
        for (const auto& l : f->list) std::printf("    failed: %s\n", l.text.c_str());
}
