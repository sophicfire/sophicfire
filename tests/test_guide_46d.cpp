// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 46D (docs/commands/batch46_plan.md): what AI clients read and get back. The nodes tool's measure lines (and so
// nodes op=reference's answer) give a Boolean solid's tight box, not its surfaces' loose one; Element Code written in a
// request keeps a ';' or an apostrophe inside a # comment; a number attribute stays a number when its first value is a
// whole number (@x = 0, then 0.7), unless it is declared :integer.
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/Document.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/ElementCode.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/GraphMeasure.h"
#include "core/nodes/Json.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"

using namespace dn::nodes;
using namespace dn::nodes::attr;

namespace {

struct Built {
    dn::Document model;
    Graph g;
    bool ok = false;
    std::string why;
    explicit Built(const std::string& request, ON::LengthUnitSystem units = ON::LengthUnitSystem::Meters)
    {
        model.setUnits(units);
        const auto req = dn::json::parse(request, &why);
        if (!req) return;
        const BuildResult b = buildGraph(g, *req);
        if (!b.ok) {
            why = b.error;
            return;
        }
        EvalContext ctx;
        ctx.model = &model;
        Evaluator ev(g);
        ev.runAll(ctx);
        ok = true;
    }
    NodeId id(const char* name) const { return findNamedNode(g, name); }
    std::string error(const char* name) const
    {
        const NodeState* s = g.state(id(name));
        return s ? s->error : "no state";
    }
    const Data& out(const char* name, const char* port) const
    {
        static const Data none;
        const NodeState* s = g.state(id(name));
        const NodeKind* k = g.kindOf(id(name));
        const int o = k ? k->outputIndex(port) : -1;
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    // The attribute `name` on the first output geometry, in its domain.
    const Column* column(const char* node, const char* name) const
    {
        const Data& d = out(node, "Geometry");
        if (d.empty()) return nullptr;
        const AttrPtr a = attributesOf(d[0]);
        return a ? a->find(name) : nullptr;
    }
};

}  // namespace

TEST(guide_46d_1_boolean_solid_measured_by_its_tight_box)
{
    // 45G: a courtyard block cut by a taller box answered "extent 80000 x 60000 x 22000" (the cutter's surfaces' box).
    Built b(R"({"nodes": [
        {"name": "outer", "kind": "sf.box_2pt", "set": {"A": "0,0,0", "B": "80000,60000,20000"}},
        {"name": "inner", "kind": "sf.box_2pt", "set": {"A": "14000,14000,-1000", "B": "66000,46000,22000"}},
        {"name": "ring", "kind": "x.solid_difference"}],
      "links": ["outer.Box -> ring.A", "inner.Box -> ring.B"]})",
            ON::LengthUnitSystem::Millimeters);
    CHECK(b.ok);
    CHECK(b.error("ring").empty());
    const Data& r = b.out("ring", "Result");
    CHECK(r.size() == 1);
    if (r.size() == 1) {
        const ON_Brep* br = r[0].asGeometry() ? ON_Brep::Cast(r[0].asGeometry()->get()) : nullptr;
        CHECK(br && br->IsSolid());
        if (br) std::printf("    the solid's own box: z %.0f to %.0f\n", br->BoundingBox().m_min.z, br->BoundingBox().m_max.z);
    }
    const OutputMeasure m = measureOutput(b.g, b.id("ring"), "Result");
    const std::string line = measureText(m);
    std::printf("    %s\n", line.c_str());
    CHECK(m.box.IsValid());
    CHECK(std::fabs(m.box.m_min.z) < 1 && std::fabs(m.box.m_max.z - 20000) < 1);
    CHECK(std::fabs(m.box.m_min.x) < 1 && std::fabs(m.box.m_max.x - 80000) < 1 && std::fabs(m.box.m_max.y - 60000) < 1);
    CHECK(line.find("extent 80000 x 60000 x 20000") != std::string::npos);
    CHECK(line.find("largest side 80000") != std::string::npos);
    // A curved solid is measured by its faces, not its control points: a sphere of radius 5000 is 10000 across.
    Built s(R"({"nodes": [{"name": "s", "kind": "sf.sphere", "set": {"Base": "0,0,0", "Radius": 5000}}]})", ON::LengthUnitSystem::Millimeters);
    CHECK(s.ok);
    for (const char* port : {"Sphere"}) {
        const NodeKind* k = s.g.kindOf(s.id("s"));
        if (!k || k->outputIndex(port) < 0) continue;
        const OutputMeasure ms = measureOutput(s.g, s.id("s"), port);
        std::printf("    %s\n", measureText(ms).c_str());
        CHECK(ms.box.IsValid() && std::fabs(ms.box.Diagonal().z - 10000) < 1);
    }
}

TEST(guide_46d_2_element_code_keeps_a_semicolon_and_an_apostrophe_in_a_comment)
{
    // 46B: "# a; b's ..." was cut at the ';' into two values, the rest of the comment ran as code and the apostrophe
    // stopped it ("unexpected '''").
    Built b(R"({"nodes": [
        {"name": "m", "kind": "mesh.box", "set": {}},
        {"name": "c", "kind": "attr.code", "set": {"Domain": "point",
            "Code": "# south faces; the north ones don't change (it's the rule)\n@x = 1; @y = 2 # two on a line; fine\n"}}],
      "links": ["m.Mesh -> c.Geometry"]})");
    CHECK(b.ok);
    if (!b.ok) std::printf("    %s\n", b.why.c_str());
    const std::string e = b.error("c");
    if (!e.empty()) std::printf("    %s\n", e.c_str());
    CHECK(e.empty());
    const Column* x = b.column("c", "x");
    const Column* y = b.column("c", "y");
    CHECK(x && y && x->size() > 0 && x->numberAt(0) == 1 && y->numberAt(0) == 2);
    // The value is one text, as typed (not two joined by a new line).
    const Data d = b.g.inputData(b.id("c"), "Code");
    CHECK(d.size() == 1);
    // Other text inputs still take ';' between several values.
    Built t(R"({"nodes": [{"name": "p", "kind": "text", "set": {"Text": "a;b;c"}}]})");
    if (t.ok && t.g.kindOf(t.id("p")) && t.g.kindOf(t.id("p"))->input("Text")) CHECK(t.g.inputData(t.id("p"), "Text").size() == 3);
}

TEST(guide_46d_3_element_code_numbers_stay_numbers)
{
    // 46B: @x = 0 made the attribute whole numbers, so a later 0.7 was stored as 0 (or 1). A number attribute is a number
    // whatever its first value; :integer still makes whole numbers.
    Built b(R"({"nodes": [
        {"name": "m", "kind": "mesh.box", "set": {}},
        {"name": "c", "kind": "attr.code", "set": {"Domain": "point", "Code": "@x = 0\nif i > 0 { @x = 0.7 }\n@k:integer = 0\nif i > 0 { @k = 2.6 }"}},
        {"name": "d", "kind": "attr.code", "set": {"Domain": "point", "Code": "@y = @x * 2\n@x = @x + 0.25"}}],
      "links": ["m.Mesh -> c.Geometry", "c.Geometry -> d.Geometry"]})");
    CHECK(b.ok);
    CHECK(b.error("c").empty() && b.error("d").empty());
    if (!b.error("c").empty()) std::printf("    %s\n", b.error("c").c_str());
    const Column* x = b.column("c", "x");
    const Column* k = b.column("c", "k");
    CHECK(x && x->type == AType::Number);
    CHECK(k && k->type == AType::Integer);
    if (x && x->size() > 1) {
        std::printf("    @x: %g, %g (%s)\n", x->numberAt(0), x->numberAt(1), typeWord(x->type));
        CHECK(x->numberAt(0) == 0 && std::fabs(x->numberAt(1) - 0.7) < 1e-12);
    }
    if (k && k->size() > 1) CHECK(k->numberAt(0) == 0 && k->numberAt(1) == 3);
    const Column* x2 = b.column("d", "x");
    const Column* y2 = b.column("d", "y");
    CHECK(x2 && y2 && x2->type == AType::Number);
    if (x2 && y2 && x2->size() > 1) CHECK(std::fabs(x2->numberAt(1) - 0.95) < 1e-12 && std::fabs(y2->numberAt(1) - 1.4) < 1e-12);
    // On a polysurface's faces (46B's windows by sun: the south face 0.7, the rest 0), then read by Building Rules.
    Built f(R"({"nodes": [
        {"name": "box", "kind": "sf.box_2pt", "set": {"A": "0,0,0", "B": "30,12,18"}},
        {"name": "c", "kind": "attr.code", "set": {"Domain": "face", "Code": "@window = -1\n@window_ratio = 0\nif ny < -0.7 {\n    @window = 3\n    @window_ratio = 0.7\n}"}},
        {"name": "b", "kind": "arch.building", "set": {"Function": "residential", "Storeys": 6}}],
      "links": ["box.Box -> c.Geometry", "c.Geometry -> b.Masses"]})");
    CHECK(f.ok && f.error("c").empty());
    const Column* wr = f.column("c", "window_ratio");
    CHECK(wr && wr->type == AType::Number);
    if (wr) {
        double hi = 0;
        for (size_t i = 0; i < wr->size(); ++i) hi = std::max(hi, wr->numberAt(i));
        std::printf("    faces' window_ratio: %s, largest %g\n", typeWord(wr->type), hi);
        CHECK(std::fabs(hi - 0.7) < 1e-12);
    }
    if (!f.error("b").empty()) std::printf("    %s\n", f.error("b").c_str());
}

TEST(guide_46d_4_windows_by_sun_with_a_whole_number_first)
{
    // 46B's example arch_windows_by_sun_46b had to write "@window_ratio = 0.0": with "= 0" the south facade's 0.7 came
    // out as 0. The same example with "= 0" gives the same windows.
    namespace fs = std::filesystem;
    const fs::path user = fs::temp_directory_path() / ("sf46d_" + std::to_string(::getpid()));
    fs::create_directories(user);
    setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    loadNodePacks(user.string(), {});
    CHECK(findKind("native:Environment/sun.path") != nullptr);
    std::ifstream in(std::string(DNURBS_SOURCE_DIR) + "/data/node_examples/index.json", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    double glass = 0;
    auto run = [&](const std::string& text, double& southRatio, std::string& type) {
        std::string why;
        const auto all = dn::json::parse(text, &why);
        const dn::json::Value* graph = nullptr;
        if (all)
            if (const auto* ex = all->get("examples"))
                for (const auto& e : ex->items)
                    if (e.str("key") == "arch_windows_by_sun_46b") graph = e.get("graph");
        if (!graph) return false;
        dn::Document model;
        model.setUnits(ON::LengthUnitSystem::Meters);
        Graph g;
        if (!buildGraph(g, *graph).ok) return false;
        EvalContext ctx;
        ctx.model = &model;
        Evaluator ev(g);
        ev.runAll(ctx);
        const NodeState* t = g.state(findNamedNode(g, "type"));
        if (!t || t->outputs.empty() || t->outputs[0].empty()) return false;
        // What Building Rules made of it: its glass, as the count and the summed box sizes.
        glass = 0;
        const NodeId fl = findNamedNode(g, "flats");
        const NodeKind* bk = g.kindOf(fl);
        const NodeState* fs = g.state(fl);
        const int gi = bk ? bk->outputIndex("Glass") : -1;
        if (fs && gi >= 0 && size_t(gi) < fs->outputs.size())
            for (const Value& v : fs->outputs[size_t(gi)])
                if (const auto* gp = v.asGeometry(); gp && *gp) glass += (*gp)->BoundingBox().Diagonal().Length();
        southRatio = 0;
        for (const Value& v : t->outputs[0]) {
            const auto* gp = v.asGeometry();
            const AttrPtr a = gp ? attributesOf(*gp) : nullptr;
            const Column* w = a ? a->find("window_ratio") : nullptr;
            if (!w) return false;
            type = typeWord(w->type);
            for (size_t i = 0; i < w->size(); ++i) southRatio = std::max(southRatio, w->numberAt(i));
        }
        return true;
    };
    double before = -1, after = -1;
    std::string tb, ta;
    CHECK(run(ss.str(), before, tb));
    const double glassBefore = glass;
    std::string whole = ss.str();
    const std::string zero = "@window_ratio = 0.0";
    const size_t at = whole.find(zero);
    CHECK(at != std::string::npos);
    if (at != std::string::npos) whole.replace(at, zero.size(), "@window_ratio = 0");
    CHECK(run(whole, after, ta));
    std::printf("    window_ratio largest: with 0.0 %g (%s), with 0 %g (%s); glass %.6g / %.6g\n", before, tb.c_str(), after, ta.c_str(),
                glassBefore, glass);
    CHECK(std::fabs(before - 0.7) < 1e-9 && std::fabs(after - 0.7) < 1e-9);
    CHECK(glassBefore > 0 && std::fabs(glass - glassBefore) < 1e-6 * glassBefore);
}
