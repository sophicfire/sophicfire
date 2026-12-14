// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 33A (docs/commands/ai_native_intents.md): the intent tool's ops expanded into calls, and those calls run here
// the way the MCP tools run them (run_command typed, select, select_parts, send_input part= / key=), on a document of
// the core alone. Also RoundHole's new counterbore and countersink. The MCP side (one undo step, dry_run, a failing step
// taken back) is run against a test instance by tests/mcp/test_intent_live.py.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Features.h"
#include "core/Hole.h"
#include "core/Intents.h"
#include "core/Meshing.h"
#include "core/ObjectInfo.h"
#include "core/PartsByIndex.h"
#include "core/PlanExpect.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(sx, 0, 0), P(sx, sy, 0), P(0, sy, 0), P(0, 0, sz), P(sx, 0, sz), P(sx, sy, sz), P(0, sy, sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

int faceTowards(const ON_Brep& b, const ON_3dVector& n)
{
    int best = -1;
    double bestDot = -2;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        ON_Plane pl;
        if (!b.m_F[i].SurfaceOf()->IsPlanar(&pl, 1e-9)) continue;
        if (b.m_F[i].m_bRev) pl.Flip();
        if (pl.zaxis * n > bestDot) bestDot = pl.zaxis * n, best = i;
    }
    return best;
}

double volume(const ON_Brep& b)
{
    dn::MeshSettings s;
    s.maxDeviation = 0.001;
    s.maxAngle = 3;
    const dn::DisplayMesh m = dn::meshBrep(b, s);
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)])) / 6;
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return std::abs(v);
}

bool near(double a, double b, double rel = 3e-3) { return std::abs(a - b) <= rel * std::max(1.0, std::abs(b)); }

dn::json::Value J(const std::string& text) { return *dn::json::parse(text); }


// A document with a command runner and the line player run_command uses.
struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Run()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    void line(const std::string& text) { player.play(dn::commandFileLines(text), "intent"); }
    std::string last(size_t n = 4) const
    {
        std::string s;
        for (size_t i = said.size() > n ? said.size() - n : 0; i < said.size(); ++i) s += " | " + said[i];
        return s;
    }
};

// Runs an intent's calls as the MCP tools would, stage after stage. False (and why) when a call fails.
struct Ran {
    bool ok = false;
    std::string why;
    std::vector<std::string> calls;
};
Ran runIntent(Run& R, const std::string& args)
{
    dn::Document& doc = R.doc;
    dn::CommandRunner& run = R.run;
    Ran r;
    std::vector<std::vector<long long>> made;
    dn::json::Value carry;
    for (int stage = 0;; ++stage) {
        const dn::IntentExpansion e = dn::expandIntent(doc, J(args), ON_Plane::World_xy, stage, made, carry);
        if (!e.why.empty()) return r.why = e.why, r;
        for (const dn::IntentStep& s : e.steps) {
            std::string why;
            const dn::json::Value a = dn::planResolveReferences(s.args, made, &why);
            if (!why.empty()) return r.why = why, r;
            r.calls.push_back(s.tool + " " + dn::json::write(a));
            std::vector<dn::ObjectId> before;
            for (const auto& o : doc.objects()) before.push_back(o.id);
            if (s.tool == "run_command") {
                R.line(a.str("command"));
            } else if (s.tool == "select") {
                std::vector<dn::ObjectId> ids;
                for (const auto& v : a.get("ids")->items) ids.push_back(dn::ObjectId(v.n));
                doc.clearSelection();
                doc.setSelection(ids);
            } else if (s.tool == "select_parts") {
                std::vector<int> idx;
                for (const auto& v : a.get("edges")->items) idx.push_back(int(v.n));
                const std::string w = dn::selectParts(doc, dn::ObjectId(a.num("id")), idx, false, "set");
                if (!w.empty()) return r.why = w, r;
            } else if (s.tool == "send_input" && a.get("key")) {
                run.typed("");
            } else if (s.tool == "send_input" && a.get("part")) {
                const dn::json::Value& p = *a.get("part");
                auto in = dn::partInput(doc, run.prompt(), dn::ObjectId(p.num("id")), int(p.num("face", -1)), -1, why);
                if (!in) return r.why = why, r;
                if (const dn::json::Value* at = p.get("at")) in->point = P(at->items[0].n, at->items[1].n, at->items[2].n);
                run.input(*in);
            } else {
                return r.why = "unexpected call " + s.tool, r;
            }
            std::vector<long long> fresh;
            for (const auto& o : doc.objects())
                if (std::find(before.begin(), before.end(), o.id) == before.end()) fresh.push_back(o.id);
            made.push_back(fresh);
        }
        if (!e.more) break;
        carry = e.carry;
    }
    if (run.active()) r.why = "left waiting: " + run.prompt().text;
    else r.ok = true;
    if (!r.ok || getenv("INTENT_TRACE")) {
        std::printf("  intent %s: %s\n", args.c_str(), r.why.c_str());
        for (const auto& c : r.calls) std::printf("    %s\n", c.c_str());
        std::printf("    said:%s\n", R.last(8).c_str());
    }
    return r;
}

const ON_Brep* brepOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

const double tol = 0.001;

}  // namespace

TEST(intent_table_and_arguments)
{
    // Every op has arguments, what it needs and an example whose op is its own, and the example reads as JSON.
    for (const dn::IntentOp& o : dn::intentOps()) {
        CHECK(!o.args.empty() && !o.needs.empty());
        auto ex = dn::json::parse(o.example);
        CHECK(ex && ex->str("op") == o.op && dn::intentArgumentError(*ex).empty());
    }
    CHECK(dn::intentOp("hole") && dn::intentOp("cut_plane") && !dn::intentOp("drill"));
    // The tool's arguments: op and dry_run first, each once.
    const auto all = dn::intentAllArguments();
    CHECK(all.size() > 10 && std::string(all[0].name) == "op" && std::string(all[1].name) == "dry_run");
    // An unknown op, and an argument of another op, are refused naming the op's own arguments.
    CHECK(dn::intentArgumentError(J(R"({"op": "drill"})")).find("no op 'drill'") != std::string::npos);
    CHECK(dn::intentArgumentError(J(R"({})")).find("needs op") != std::string::npos);
    const std::string e = dn::intentArgumentError(J(R"({"op": "fillet", "id": 1, "radius": 2, "diameter": 3})"));
    CHECK(e.find("does not take diameter") != std::string::npos && e.find("edges, feature, face, radius") != std::string::npos);
    // find_commands' words.
    auto q = dn::intentOpsForQuery("drill a counterbored hole");
    CHECK(!q.empty() && std::string(q.front()->op) == "hole");
    q = dn::intentOpsForQuery("cut in half");
    CHECK(!q.empty() && std::string(q.front()->op) == "cut_plane");
    CHECK(dn::intentOpsForQuery("make a sphere").empty());
}

TEST(round_hole_heads)
{
    auto plate = box(30, 30, 10);
    const ON_3dVector down(0, 0, -1);
    // A counterbore D11 x 5 on a D6 through hole.
    dn::HoleHead cb;
    cb.kind = dn::HoleHead::Kind::Counterbore, cb.diameter = 11, cb.depth = 5;
    auto r = dn::roundHole(*plate, P(15, 15, 10), down, 6, 0, tol, cb);
    CHECK(r.brep && r.brep->IsSolid() && near(volume(*r.brep), 9000 - ON_PI * 9 * 5 - ON_PI * 30.25 * 5));
    if (r.brep) {
        // list_features names it a counterbored hole.
        const dn::FeatureSet fs = dn::recognizeFeatures(*r.brep, tol);
        bool found = false;
        for (const auto& f : fs.features)
            if (f.type == "hole" && f.info.get("counterbore")) {
                const dn::Info* d = f.info.get("counterbore")->get("diameter");
                const dn::Info* h = f.info.get("counterbore")->get("depth");
                found = d && h && near(d->number, 11, 1e-3) && near(h->number, 5, 1e-3);
            }
        CHECK(found);
    }
    // A countersink D12 at 90 degrees: the cone is 3 deep at the hole's radius 3 (cone from radius 6 to 3).
    dn::HoleHead cs;
    cs.kind = dn::HoleHead::Kind::Countersink, cs.diameter = 12, cs.angle = 90;
    auto s = dn::roundHole(*plate, P(15, 15, 10), down, 6, 0, tol, cs);
    const double frustum = ON_PI * 3 / 3 * (36 + 18 + 9);
    CHECK(s.brep && s.brep->IsSolid() && near(volume(*s.brep), 9000 - ON_PI * 9 * 7 - frustum));
    // Refused: a head no wider than the hole, a counterbore as deep as a blind hole.
    cb.diameter = 6;
    CHECK(!dn::roundHole(*plate, P(15, 15, 10), down, 6, 0, tol, cb).brep);
    cb.diameter = 11, cb.depth = 4;
    CHECK(!dn::roundHole(*plate, P(15, 15, 10), down, 6, 4, tol, cb).brep);
}

TEST(round_hole_head_options)
{
    // RoundHole Head=Counterbore HeadDiameter=11 HeadDepth=5 as typed.
    Run R;
    dn::Document& doc = R.doc;
    dn::CommandRunner& run = R.run;
    auto plate = box(30, 30, 10);
    const auto id = doc.add(*plate);
    R.line("RoundHole Diameter=6 Depth=Through Head=Counterbore HeadDiameter=11 HeadDepth=5");
    CHECK(run.active());
    bool shows = false;
    for (const auto& o : run.prompt().options) shows = shows || (o.name == "HeadDepth" && o.value == "5");
    CHECK(shows);
    run.input(dn::Input::pickedFace(id, faceTowards(*plate, ON_3dVector::ZAxis), P(15, 15, 10)));
    run.typed("");
    CHECK(!run.active() && near(volume(*brepOf(doc, id)), 9000 - ON_PI * 9 * 5 - ON_PI * 30.25 * 5));
    // Head=None again for the next run (remembered otherwise).
    R.line("RoundHole Head=None");
    bool noHead = false;
    for (const auto& o : run.prompt().options) noHead = noHead || (o.name == "Head" && o.value == "None");
    CHECK(noHead);
    run.typed("");
}

TEST(intent_hole)
{
    Run R;
    dn::Document& doc = R.doc;
    dn::CommandRunner& run = R.run;
    auto b = box(40, 30, 10);
    const auto id = doc.add(*b);
    const int top = faceTowards(*b, ON_3dVector::ZAxis);
    const std::string on = R"("on": {"id": )" + std::to_string(id) + R"(, "face": )" + std::to_string(top) + "}";
    // Row 1: the middle of the top, D6 through.
    const dn::IntentExpansion e = dn::expandIntent(doc, J(R"({"op": "hole", )" + on + R"(, "diameter": 6, "through": true})"), ON_Plane::World_xy, 0, {});
    CHECK(e.why.empty() && e.steps.size() == 3 && !e.more);
    CHECK(e.steps[0].tool == "run_command" && e.steps[0].args.str("command").find("RoundHole Diameter=6 Depth=Through") == 0);
    const dn::json::Value* at = e.steps[1].args.get("part") ? e.steps[1].args.get("part")->get("at") : nullptr;
    CHECK(at && near(at->items[0].n, 20) && near(at->items[1].n, 15) && near(at->items[2].n, 10));
    Ran r = runIntent(R, R"({"op": "hole", )" + on + R"(, "diameter": 6, "through": true})");
    CHECK(r.ok && near(volume(*brepOf(doc, id)), 12000 - ON_PI * 9 * 10));
    // Row 2: offset along the face's x and y, counterbored.
    const int top2 = faceTowards(*brepOf(doc, id), ON_3dVector::ZAxis);
    r = runIntent(R,
                  R"({"op": "hole", "on": {"id": )" + std::to_string(id) + R"(, "face": )" + std::to_string(top2) +
                      R"(}, "offset": [-12, 0], "diameter": 6, "depth": 8, "counterbore": {"diameter": 11, "depth": 5}})");
    CHECK(r.ok && near(volume(*brepOf(doc, id)), 12000 - ON_PI * 9 * 10 - ON_PI * 9 * 3 - ON_PI * 30.25 * 5));
    // at a point; and a hole by the object's name.
    doc.setObjectName(id, "plate");
    const int top3 = faceTowards(*brepOf(doc, id), ON_3dVector::ZAxis);
    (void)top3;
    r = runIntent(R, R"({"op": "hole", "on": {"id": "plate"}, "at": [35, 25, 10], "diameter": 4, "through": true})");
    CHECK(r.ok && near(volume(*brepOf(doc, id)), 12000 - ON_PI * 9 * 10 - ON_PI * 9 * 3 - ON_PI * 30.25 * 5 - ON_PI * 4 * 10));
    // Refused: depth and through both, no diameter, a face that is not there, a point off the solid.
    CHECK(!dn::expandIntent(doc, J(R"({"op": "hole", )" + on + R"(, "diameter": 6, "depth": 2, "through": true})"), ON_Plane::World_xy, 0, {}).why.empty());
    CHECK(dn::expandIntent(doc, J(R"({"op": "hole", )" + on + R"(, "through": true})"), ON_Plane::World_xy, 0, {}).why.find("diameter") != std::string::npos);
    CHECK(dn::expandIntent(doc, J(R"({"op": "hole", "on": {"id": )" + std::to_string(id) + R"(, "face": 99}, "diameter": 6, "through": true})"),
                           ON_Plane::World_xy, 0, {}).why.find("has faces 0 to") != std::string::npos);
    CHECK(dn::expandIntent(doc, J(R"({"op": "hole", "on": {"id": )" + std::to_string(id) + R"(}, "at": [20, 15, 30], "diameter": 6, "through": true})"),
                           ON_Plane::World_xy, 0, {}).why.find("off face") != std::string::npos);
}

TEST(intent_fillet_chamfer)
{
    Run R;
    dn::Document& doc = R.doc;
    dn::CommandRunner& run = R.run;
    auto b = box(40, 30, 10);
    const auto id = doc.add(*b);
    const int top = faceTowards(*b, ON_3dVector::ZAxis);
    // One edge of the top, radius 2 (the four edges round a face meet at corners: OCCT's FilletEdge, which the app uses,
    // rounds them; tests/mcp/test_intent_live.py runs that), and the face= form expanded to its four edges.
    const dn::IntentExpansion fe = dn::expandIntent(doc, J(R"({"op": "fillet", "id": )" + std::to_string(id) + R"(, "face": )" + std::to_string(top) + R"(, "radius": 2})"),
                                                    ON_Plane::World_xy, 0, {});
    CHECK(fe.why.empty() && fe.steps.size() == 2 && fe.steps[0].tool == "select_parts" && fe.steps[0].args.get("edges")->items.size() == 4);
    Ran r = runIntent(R, R"({"op": "fillet", "id": )" + std::to_string(id) + R"(, "edges": [4], "radius": 2})");
    CHECK(r.ok);
    const ON_Brep* f = brepOf(doc, id);
    const double cut = 4 - ON_PI;
    CHECK(f && f->IsSolid() && (near(volume(*f), 12000 - cut * 40) || near(volume(*f), 12000 - cut * 30)));
    // Row 3: a hole's rim rounded through feature=.
    Run R2;
    dn::Document& doc2 = R2.doc;
    dn::CommandRunner& run2 = R2.run;
    const auto id2 = doc2.add(*box(30, 30, 10));
    const int top2 = faceTowards(*brepOf(doc2, id2), ON_3dVector::ZAxis);
    r = runIntent(R2, R"({"op": "hole", "on": {"id": )" + std::to_string(id2) + R"(, "face": )" + std::to_string(top2) + R"(}, "diameter": 8, "through": true})");
    CHECK(r.ok);
    const dn::FeatureSet fs = dn::recognizeFeatures(*brepOf(doc2, id2), tol);
    int hole = -1;
    for (size_t i = 0; i < fs.features.size(); ++i)
        if (fs.features[i].type == "hole") hole = int(i);
    CHECK(hole >= 0);
    const double before = volume(*brepOf(doc2, id2));
    r = runIntent(R2, R"({"op": "fillet", "id": )" + std::to_string(id2) + R"(, "feature": )" + std::to_string(hole) + R"(, "radius": 1})");
    CHECK(r.ok && brepOf(doc2, id2)->IsSolid() && volume(*brepOf(doc2, id2)) < before - 1);
    // A chamfer on two edges.
    Run R3;
    dn::Document& doc3 = R3.doc;
    dn::CommandRunner& run3 = R3.run;
    const auto id3 = doc3.add(*box(20, 20, 20));
    r = runIntent(R3, R"({"op": "chamfer", "id": )" + std::to_string(id3) + R"(, "edges": [0], "distance": 2})");
    CHECK(r.ok && near(volume(*brepOf(doc3, id3)), 8000 - 2 * 20));
    // One of edges / feature / face, and the radius.
    CHECK(!dn::expandIntent(doc3, J(R"({"op": "fillet", "id": )" + std::to_string(id3) + R"(, "radius": 1})"), ON_Plane::World_xy, 0, {}).why.empty());
    CHECK(!dn::expandIntent(doc3, J(R"({"op": "fillet", "id": )" + std::to_string(id3) + R"(, "edges": [0]})"), ON_Plane::World_xy, 0, {}).why.empty());
}

TEST(intent_boss_pocket_shell)
{
    Run R;
    dn::Document& doc = R.doc;
    dn::CommandRunner& run = R.run;
    auto b = box(40, 30, 10);
    const auto id = doc.add(*b);
    const int top = faceTowards(*b, ON_3dVector::ZAxis);
    const std::string on = R"("on": {"id": )" + std::to_string(id) + R"(, "face": )" + std::to_string(top) + "}";
    // A round boss D12 x 6 on the top: one solid, 12000 + 36 pi * 6.
    Ran r = runIntent(R, R"({"op": "boss", )" + on + R"(, "diameter": 12, "height": 6})");
    CHECK(r.ok);
    long long solid = 0;
    for (const auto& o : doc.objects()) solid = o.id;
    CHECK(doc.objects().size() == 1 && near(volume(*brepOf(doc, dn::ObjectId(solid))), 12000 + ON_PI * 36 * 6));
    // A rectangular pocket 10 x 6 x 4 in the bottom.
    const int bottom = faceTowards(*brepOf(doc, dn::ObjectId(solid)), -ON_3dVector::ZAxis);
    r = runIntent(R, R"({"op": "pocket", "on": {"id": )" + std::to_string(solid) + R"(, "face": )" + std::to_string(bottom) +
                                R"(}, "shape": "rect", "size": [10, 6], "depth": 4})");
    for (const auto& o : doc.objects()) solid = o.id;
    CHECK(r.ok && doc.objects().size() == 1 && near(volume(*brepOf(doc, dn::ObjectId(solid))), 12000 + ON_PI * 36 * 6 - 240));
    // Shell: a 20 cube open at its top, walls 2: 8000 - 16 x 16 x 18.
    Run R2;
    dn::Document& doc2 = R2.doc;
    dn::CommandRunner& run2 = R2.run;
    auto c = box(20, 20, 20);
    const auto id2 = doc2.add(*c);
    r = runIntent(R2, R"({"op": "shell", "id": )" + std::to_string(id2) + R"(, "open_faces": [)" +
                                  std::to_string(faceTowards(*c, ON_3dVector::ZAxis)) + R"(], "thickness": 2})");
    CHECK(r.ok && near(volume(*brepOf(doc2, id2)), 8000 - 16 * 16 * 18));
}

TEST(intent_cut_plane)
{
    // Row 4: a 40 x 30 x 10 box cut at z 4, keep above: a closed 40 x 30 x 6 solid, nothing else left.
    Run R;
    dn::Document& doc = R.doc;
    dn::CommandRunner& run = R.run;
    const auto id = doc.add(*box(40, 30, 10));
    Ran r = runIntent(R, R"({"op": "cut_plane", "id": )" + std::to_string(id) +
                                   R"(, "plane": {"origin": [0, 0, 4], "normal": [0, 0, 1]}, "keep": "above"})");
    CHECK(r.ok && doc.objects().size() == 1);
    if (r.ok && doc.objects().size() == 1) {
        const ON_Brep* k = ON_Brep::Cast(doc.objects().front().geometry.get());
        const ON_BoundingBox bb = dn::objectBox(doc, doc.objects().front());
        CHECK(k && k->IsSolid() && near(volume(*k), 40 * 30 * 6) && near(bb.Min().z, 4) && near(bb.Max().z, 10));
    }
    // keep below with a slanted plane; both: two closed pieces whose volumes add up.
    Run R2;
    dn::Document& doc2 = R2.doc;
    dn::CommandRunner& run2 = R2.run;
    const auto id2 = doc2.add(*box(20, 20, 20));
    r = runIntent(R2, R"({"op": "cut_plane", "id": )" + std::to_string(id2) + R"(, "plane": {"origin": [10, 10, 10], "normal": [1, 0, 1]}})");
    CHECK(r.ok && doc2.objects().size() == 2);
    double sum = 0;
    for (const auto& o : doc2.objects()) {
        const ON_Brep* k = ON_Brep::Cast(o.geometry.get());
        CHECK(k && k->IsSolid());
        if (k) sum += volume(*k);
    }
    CHECK(near(sum, 8000));
    // A plane that misses: refused before anything is made.
    dn::Document doc3;
    const auto id3 = doc3.add(*box(10, 10, 10));
    CHECK(dn::expandIntent(doc3, J(R"({"op": "cut_plane", "id": )" + std::to_string(id3) + R"(, "plane": {"origin": [0, 0, 50], "normal": [0, 0, 1]}})"),
                           ON_Plane::World_xy, 0, {}).why.find("misses") != std::string::npos);
}

// N-G2 (docs/commands/node_editor_gh.md, 修正轮): planes square to x and y and a slanted one, keep above / below / both. An
// upright plane used to stop at Plane 3Point's "no width or length" (its third point was read in the construction plane).
TEST(intent_cut_plane_upright)
{
    struct Case {
        const char* normal;
        const char* keep;
        size_t pieces;
        double volume;  // of what is kept
    };
    // A 40 x 30 x 20 box from the origin; planes through (10, 10, 5).
    const Case cases[] = {
        {"[1, 0, 0]", "above", 1, 30 * 30 * 20}, {"[1, 0, 0]", "below", 1, 10 * 30 * 20}, {"[1, 0, 0]", "both", 2, 40 * 30 * 20},
        {"[0, 1, 0]", "above", 1, 40 * 20 * 20}, {"[0, 1, 0]", "below", 1, 40 * 10 * 20}, {"[0, 1, 0]", "both", 2, 40 * 30 * 20},
        {"[0, -1, 0]", "above", 1, 40 * 10 * 20}, {"[1, 1, 1]", "both", 2, 40 * 30 * 20},
    };
    for (const Case& c : cases) {
        Run R;
        const auto id = R.doc.add(*box(40, 30, 20));
        const Ran r = runIntent(R, R"({"op": "cut_plane", "id": )" + std::to_string(id) + R"(, "plane": {"origin": [10, 10, 5], "normal": )" +
                                       c.normal + R"(}, "keep": ")" + c.keep + R"("})");
        CHECK(r.ok && R.doc.objects().size() == c.pieces);
        double sum = 0;
        for (const auto& o : R.doc.objects()) {
            const ON_Brep* k = ON_Brep::Cast(o.geometry.get());
            CHECK(k && k->IsSolid());
            if (k) sum += volume(*k);
        }
        CHECK(near(sum, c.volume));
    }
    // Slanted, keep above: the piece on the normal's side, its volume by the plane x + y + z = 25.
    Run R;
    const auto id = R.doc.add(*box(40, 30, 20));
    const Ran r = runIntent(R, R"({"op": "cut_plane", "id": )" + std::to_string(id) +
                                   R"(, "plane": {"origin": [10, 10, 5], "normal": [1, 1, 1]}, "keep": "above"})");
    CHECK(r.ok && R.doc.objects().size() == 1);
    if (r.ok && R.doc.objects().size() == 1) {
        // Below is the corner x + y + z <= 25 (a 25 tetrahedron less its tip above z 20).
        const double below = 25.0 * 25 * 25 / 6 - 5.0 * 5 * 5 / 6;
        CHECK(near(volume(*ON_Brep::Cast(R.doc.objects().front().geometry.get())), 40 * 30 * 20 - below));
    }
}
